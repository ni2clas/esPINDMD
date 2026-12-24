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

#pragma once

#include <Arduino.h>
#include <mbedtls/md.h>
#include <psa/crypto.h>

#include <functional>
#include <string>

#include "network/CertificateFiles.hpp"

namespace network::certificate {

// A certificate of an own or a public CA can replace the self-signed one,
// e.g. so browsers trust the web interface without asking. It is imported
// in the web interface or copied onto the SD card, the key is encrypted
// with the device key like the client key of MQTT.
constexpr const char* PROBLEM = "Web interface";
constexpr certificate_files::Files IMPORTED_FILES = {
    PROBLEM, "/certs/web", "/certs/web/server.crt", "/certs/web/server.key",
    "/certs/web/server.key.enc"};

// The key and the certificate are kept in the internal flash only, apart
// from the configuration, so the private key never ends up on the SD card
constexpr const char* NVS_NAMESPACE = "espindmd-tls";
constexpr const char* NVS_KEY_KEY = "key";
constexpr const char* NVS_KEY_CERTIFICATE = "crt";
constexpr const char* NVS_KEY_HOSTNAME = "host";
constexpr const char* NVS_KEY_ALGORITHM = "alg";

enum class KeyType { ECDSA, RSA };

/**
 * Key algorithm of the certificate. The server signs every TLS handshake
 * with the key. The ESP32-S3 has no ECC accelerator, so a larger curve
 * slows down every new connection. RSA uses its RSA accelerator, but the
 * key generation searches for large primes, which takes long for large
 * keys.
 */
struct KeyAlgorithm {
  // Stored with the certificate, a different one generates a new one. Also
  // the value of the setting.
  const char* name;
  KeyType type;
  // Size of the curve or the modulus
  size_t bits;
  psa_algorithm_t hash;
  mbedtls_md_type_t md;
};

// The algorithms browsers accept for the certificate of a server, the
// first one is the default
constexpr KeyAlgorithm KEY_ALGORITHMS[] = {
    {"ECDSA P-256", KeyType::ECDSA, 256, PSA_ALG_SHA_256, MBEDTLS_MD_SHA256},
    {"ECDSA P-384", KeyType::ECDSA, 384, PSA_ALG_SHA_384, MBEDTLS_MD_SHA384},
    {"RSA 2048", KeyType::RSA, 2048, PSA_ALG_SHA_256, MBEDTLS_MD_SHA256},
    {"RSA 3072", KeyType::RSA, 3072, PSA_ALG_SHA_256, MBEDTLS_MD_SHA256},
    {"RSA 4096", KeyType::RSA, 4096, PSA_ALG_SHA_256, MBEDTLS_MD_SHA256},
};
// Names of the algorithms ending with nullptr, the options of the setting
constexpr const char* const KEY_ALGORITHM_NAMES[] = {
    KEY_ALGORITHMS[0].name, KEY_ALGORITHMS[1].name, KEY_ALGORITHMS[2].name,
    KEY_ALGORITHMS[3].name, KEY_ALGORITHMS[4].name, nullptr};
static_assert(sizeof(KEY_ALGORITHM_NAMES) / sizeof(KEY_ALGORITHM_NAMES[0]) ==
                  sizeof(KEY_ALGORITHMS) / sizeof(KEY_ALGORITHMS[0]) + 1,
              "Every key algorithm needs its name in KEY_ALGORITHM_NAMES");
// Algorithm of the key. Changing it replaces the certificate on the next
// boot, the browser then asks to trust the new one.
inline std::string algorithm = KEY_ALGORITHMS[0].name;

// Key algorithm selected by the configuration
inline const KeyAlgorithm& keyAlgorithm() {
  for (const KeyAlgorithm& key : KEY_ALGORITHMS) {
    if (algorithm == key.name) return key;
  }
  return KEY_ALGORITHMS[0];
}
// The clock is usually not set when the certificate is generated, so the
// validity does not depend on it. Browsers ask to trust self-signed
// certificates regardless of their validity.
constexpr const char* VALID_FROM = "20250101000000";
constexpr const char* VALID_UNTIL = "20491231235959";
// Fits the key of RSA 4096 (about 3.3 kB) and its certificate. NVS stores
// strings of up to 4000 bytes.
constexpr size_t PEM_BUFFER_SIZE = 4000;

/**
 * Self-signed certificate of the web interface, using an ECDSA or RSA key
 * generated on the device. It is created on the first boot and kept across
 * reboots and updates, so the browser only asks to trust it once. Its
 * SHA-256 fingerprint allows checking that the browser shows the
 * certificate of this device.
 */
class Certificate {
 private:
  std::string _key_pem;
  std::string _certificate_pem;
  std::string _fingerprint;
  std::string _algorithm;
  bool _imported = false;
  std::string _issuer;
  std::string _valid_until;

  bool loadImported();

  bool load(const std::string& hostname);
  bool generate(const std::string& hostname);
  bool computeFingerprint();

 public:
  // Loads the imported certificate, otherwise the self-signed one,
  // generating a new one if none matches the hostname and the key
  // algorithm. on_generate is invoked before
  // generating, which takes a moment.
  bool begin(const std::string& hostname,
             const std::function<void()>& on_generate = nullptr);
  bool ready() const;
  // Deletes the stored self-signed certificate, a new one is generated on
  // the next boot. An imported one is kept.
  static bool remove();

  // PEM including the terminating null byte, as expected by the server
  const std::string& keyPem() const;
  const std::string& certificatePem() const;
  // SHA-256 of the certificate, e.g. "AB:CD:..."
  const std::string& fingerprint() const;
  // Key algorithm of the loaded certificate, e.g. "ECDSA P-256"
  const char* algorithm() const;
  // Whether the imported certificate is used instead of the self-signed one
  bool imported() const;
  // Issuer of the certificate, e.g. "CN=Home CA", and the end of its
  // validity, e.g. "2027-12-24 10:04"
  const std::string& issuer() const;
  const std::string& validUntil() const;
};

}  // namespace network::certificate
