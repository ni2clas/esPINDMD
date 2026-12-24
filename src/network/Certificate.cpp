/**
 *  Copyright 2025 Niklas Meyer
 *
 *  Licensed under the Apache License, Version 2.0 (the "License");
 *  you may not use this file except in compliance with the License.
 *  You may obtain a copy of the License at
 *
 *  http://www.apache.org/licenses/LICENSE-2.0
 *
 *  Unless required by applicable law or agreed to in writing, software
 *  distributed under the License is distributed on an "AS IS" BASIS,
 *  WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 *  See the License for the specific language governing permissions and
 *  limitations under the License.
 */

#include "Certificate.hpp"

#include <Preferences.h>
#include <esp_random.h>
#include <mbedtls/asn1.h>
#include <mbedtls/pk.h>
#include <mbedtls/x509_crt.h>
#include <psa/crypto.h>

#include <memory>

#include "storage/FlashGuard.hpp"

namespace network::certificate {

namespace {

// id-kp-serverAuth (1.3.6.1.5.5.7.3.1), marks the certificate for servers
constexpr unsigned char OID_SERVER_AUTH[] = {0x2b, 0x06, 0x01, 0x05,
                                             0x05, 0x07, 0x03, 0x01};
constexpr size_t SERIAL_LENGTH = 16;

/**
 * Function used to generate an ECDSA or RSA key pair inside PSA and copy it
 * into a PK context, as used for signing the certificate
 */
bool generateKey(mbedtls_pk_context& pk) {
  if (psa_crypto_init() != PSA_SUCCESS) return false;
  const KeyAlgorithm& key = keyAlgorithm();
  psa_key_attributes_t attributes = PSA_KEY_ATTRIBUTES_INIT;
  if (key.type == KeyType::RSA) {
    psa_set_key_type(&attributes, PSA_KEY_TYPE_RSA_KEY_PAIR);
    psa_set_key_algorithm(&attributes, PSA_ALG_RSA_PKCS1V15_SIGN(key.hash));
  } else {
    psa_set_key_type(&attributes,
                     PSA_KEY_TYPE_ECC_KEY_PAIR(PSA_ECC_FAMILY_SECP_R1));
    psa_set_key_algorithm(&attributes, PSA_ALG_ECDSA(key.hash));
  }
  psa_set_key_bits(&attributes, key.bits);
  psa_set_key_usage_flags(&attributes,
                          PSA_KEY_USAGE_SIGN_HASH | PSA_KEY_USAGE_EXPORT);
  psa_key_id_t key_id = 0;
  if (psa_generate_key(&attributes, &key_id) != PSA_SUCCESS) return false;
  bool ok = mbedtls_pk_copy_from_psa(key_id, &pk) == 0;
  psa_destroy_key(key_id);
  return ok;
}

/**
 * Function used to get the key usage: signing the handshakes, and with RSA
 * also the key exchange of the TLS 1.2 cipher suites without ECDHE, which
 * encrypt the secret with the key
 */
unsigned char keyUsage() {
  unsigned char usage = MBEDTLS_X509_KU_DIGITAL_SIGNATURE;
  if (keyAlgorithm().type == KeyType::RSA) {
    usage |= MBEDTLS_X509_KU_KEY_ENCIPHERMENT;
  }
  return usage;
}

}  // namespace

/**
 * Function used to load the stored certificate or to generate a new one
 *
 * @param hostname Name the certificate is issued for, e.g. esPINDMD-a1b2c3
 * @return false if no certificate is available, the server can't start
 */
bool Certificate::begin(const std::string& hostname,
                        const std::function<void()>& on_generate) {
  if (loadImported()) return true;
  _algorithm = keyAlgorithm().name;
  if (load(hostname) && computeFingerprint()) return true;

  Serial.printf(
      "Certificate: Generating a new %s key and self-signed certificate, "
      "this takes a moment...\r\n",
      keyAlgorithm().name);
  if (on_generate) on_generate();
  uint32_t started = millis();
  if (!generate(hostname) || !computeFingerprint()) {
    Serial.println("Certificate: Failed to generate the certificate");
    _key_pem.clear();
    _certificate_pem.clear();
    return false;
  }
  Serial.printf("Certificate: Generated the certificate in %lu ms\r\n",
                static_cast<unsigned long>(millis() - started));
  Preferences preferences;
  storage::flash::Guard flash_guard;
  bool stored =
      preferences.begin(NVS_NAMESPACE, false) &&
      preferences.putString(NVS_KEY_KEY, _key_pem.c_str()) > 0 &&
      preferences.putString(NVS_KEY_CERTIFICATE, _certificate_pem.c_str()) >
          0 &&
      preferences.putString(NVS_KEY_HOSTNAME, hostname.c_str()) > 0 &&
      preferences.putString(NVS_KEY_ALGORITHM, keyAlgorithm().name) > 0;
  preferences.end();
  // Still usable until the next boot, the browser then asks again
  if (!stored) Serial.println("Certificate: Failed to store the certificate");
  return true;
}

/**
 * Function used to load the imported certificate, if there is one
 *
 * @return false if there is none or it can't be used, the self-signed one
 *         is used then
 */
bool Certificate::loadImported() {
  bool found = false;
  if (!certificate_files::load(IMPORTED_FILES, _certificate_pem, _key_pem,
                               found) ||
      !found || !computeFingerprint()) {
    if (found) {
      Serial.println(
          "Certificate: The imported certificate can't be used, using the "
          "self-signed one");
    }
    certificate_files::wipe(_key_pem);
    _certificate_pem.clear();
    return false;
  }
  // The type and size of the key, shown like the generated ones
  mbedtls_pk_context pk;
  mbedtls_pk_init(&pk);
  _algorithm = "Unknown key";
  if (mbedtls_pk_parse_key(
          &pk, reinterpret_cast<const unsigned char*>(_key_pem.c_str()),
          _key_pem.length() + 1, nullptr, 0) == 0) {
    psa_key_type_t type = mbedtls_pk_get_key_type(&pk);
    std::string bits = std::to_string(mbedtls_pk_get_bitlen(&pk));
    if (PSA_KEY_TYPE_IS_ECC(type)) _algorithm = "ECDSA P-" + bits;
    if (PSA_KEY_TYPE_IS_RSA(type)) _algorithm = "RSA " + bits;
  }
  mbedtls_pk_free(&pk);
  _imported = true;
  Serial.printf("Certificate: Using the imported certificate %s\r\n",
                IMPORTED_FILES.certificate);
  return true;
}

bool Certificate::remove() {
  Preferences preferences;
  storage::flash::Guard flash_guard;
  if (!preferences.begin(NVS_NAMESPACE, false)) return false;
  bool ok = preferences.clear();
  preferences.end();
  return ok;
}

bool Certificate::load(const std::string& hostname) {
  Preferences preferences;
  // Opening read only fails if nothing was stored yet
  if (!preferences.begin(NVS_NAMESPACE, true)) return false;
  bool complete = preferences.isKey(NVS_KEY_KEY) &&
                  preferences.isKey(NVS_KEY_CERTIFICATE) &&
                  preferences.isKey(NVS_KEY_HOSTNAME) &&
                  preferences.isKey(NVS_KEY_ALGORITHM);
  // Certificates of older firmware without the algorithm are replaced
  if (complete &&
      preferences.getString(NVS_KEY_HOSTNAME).equals(hostname.c_str()) &&
      preferences.getString(NVS_KEY_ALGORITHM).equals(keyAlgorithm().name)) {
    _key_pem = preferences.getString(NVS_KEY_KEY).c_str();
    _certificate_pem = preferences.getString(NVS_KEY_CERTIFICATE).c_str();
  }
  preferences.end();
  return !_key_pem.empty() && !_certificate_pem.empty();
}

bool Certificate::generate(const std::string& hostname) {
  mbedtls_pk_context pk;
  mbedtls_pk_init(&pk);
  mbedtls_x509write_cert crt;
  mbedtls_x509write_crt_init(&crt);
  auto pem = std::make_unique<unsigned char[]>(PEM_BUFFER_SIZE);

  std::string local_name = hostname + ".local";
  std::string subject = "CN=" + local_name + ",O=esPINDMD";
  // Reachable using mDNS as well as by the plain hostname, e.g. if the
  // router registers the DHCP hostnames in its DNS
  mbedtls_x509_san_list san_plain = {};
  san_plain.node.type = MBEDTLS_X509_SAN_DNS_NAME;
  san_plain.node.san.unstructured_name.p =
      reinterpret_cast<unsigned char*>(const_cast<char*>(hostname.data()));
  san_plain.node.san.unstructured_name.len = hostname.length();
  mbedtls_x509_san_list san_local = {};
  san_local.node.type = MBEDTLS_X509_SAN_DNS_NAME;
  san_local.node.san.unstructured_name.p =
      reinterpret_cast<unsigned char*>(const_cast<char*>(local_name.data()));
  san_local.node.san.unstructured_name.len = local_name.length();
  san_local.next = &san_plain;

  mbedtls_asn1_sequence server_auth = {};
  server_auth.buf.tag = MBEDTLS_ASN1_OID;
  server_auth.buf.len = sizeof(OID_SERVER_AUTH);
  server_auth.buf.p = const_cast<unsigned char*>(OID_SERVER_AUTH);

  // Positive and non-zero, as required for serial numbers
  unsigned char serial[SERIAL_LENGTH];
  esp_fill_random(serial, sizeof(serial));
  serial[0] = (serial[0] & 0x7f) | 0x40;

  bool ok = generateKey(pk);
  if (ok) {
    mbedtls_x509write_crt_set_version(&crt, MBEDTLS_X509_CRT_VERSION_3);
    mbedtls_x509write_crt_set_md_alg(&crt, keyAlgorithm().md);
    mbedtls_x509write_crt_set_subject_key(&crt, &pk);
    // Self-signed, the device is its own issuer
    mbedtls_x509write_crt_set_issuer_key(&crt, &pk);
    ok = mbedtls_x509write_crt_set_serial_raw(&crt, serial, sizeof(serial)) ==
             0 &&
         mbedtls_x509write_crt_set_subject_name(&crt, subject.c_str()) == 0 &&
         mbedtls_x509write_crt_set_issuer_name(&crt, subject.c_str()) == 0 &&
         mbedtls_x509write_crt_set_validity(&crt, VALID_FROM, VALID_UNTIL) ==
             0 &&
         mbedtls_x509write_crt_set_basic_constraints(&crt, 0, -1) == 0 &&
         mbedtls_x509write_crt_set_key_usage(&crt, keyUsage()) == 0 &&
         mbedtls_x509write_crt_set_ext_key_usage(&crt, &server_auth) == 0 &&
         mbedtls_x509write_crt_set_subject_alternative_name(&crt, &san_local) ==
             0;
  }
  if (ok) {
    ok = mbedtls_x509write_crt_pem(&crt, pem.get(), PEM_BUFFER_SIZE) == 0;
    if (ok) _certificate_pem = reinterpret_cast<char*>(pem.get());
  }
  if (ok) {
    ok = mbedtls_pk_write_key_pem(&pk, pem.get(), PEM_BUFFER_SIZE) == 0;
    if (ok) _key_pem = reinterpret_cast<char*>(pem.get());
  }
  // The buffer held the private key
  memset(pem.get(), 0, PEM_BUFFER_SIZE);
  mbedtls_x509write_crt_free(&crt);
  mbedtls_pk_free(&pk);
  return ok;
}

bool Certificate::computeFingerprint() {
  mbedtls_x509_crt crt;
  mbedtls_x509_crt_init(&crt);
  // The length includes the terminating null byte for PEM
  bool ok =
      mbedtls_x509_crt_parse(
          &crt,
          reinterpret_cast<const unsigned char*>(_certificate_pem.c_str()),
          _certificate_pem.length() + 1) == 0;
  if (ok) {
    char issuer[256];
    _issuer = mbedtls_x509_dn_gets(issuer, sizeof(issuer), &crt.issuer) > 0
                  ? issuer
                  : "";
    char until[24];
    snprintf(until, sizeof(until), "%04d-%02d-%02d %02d:%02d",
             crt.valid_to.year, crt.valid_to.mon, crt.valid_to.day,
             crt.valid_to.hour, crt.valid_to.min);
    _valid_until = until;
  }
  uint8_t digest[32];
  size_t digest_length = 0;
  ok = ok && psa_crypto_init() == PSA_SUCCESS &&
       psa_hash_compute(PSA_ALG_SHA_256, crt.raw.p, crt.raw.len, digest,
                        sizeof(digest), &digest_length) == PSA_SUCCESS;
  mbedtls_x509_crt_free(&crt);
  if (!ok) return false;

  static const char digits[] = "0123456789ABCDEF";
  _fingerprint.clear();
  for (size_t i = 0; i < digest_length; i++) {
    if (i > 0) _fingerprint += ':';
    _fingerprint += digits[digest[i] >> 4];
    _fingerprint += digits[digest[i] & 0x0f];
  }
  return true;
}

bool Certificate::ready() const {
  return !_key_pem.empty() && !_certificate_pem.empty();
}

const std::string& Certificate::keyPem() const { return _key_pem; }

const std::string& Certificate::certificatePem() const {
  return _certificate_pem;
}

const std::string& Certificate::fingerprint() const { return _fingerprint; }

const char* Certificate::algorithm() const { return _algorithm.c_str(); }

bool Certificate::imported() const { return _imported; }

const std::string& Certificate::issuer() const { return _issuer; }

const std::string& Certificate::validUntil() const { return _valid_until; }

}  // namespace network::certificate
