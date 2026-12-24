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

#include "CertificateFiles.hpp"

#include <mbedtls/pk.h>
#include <mbedtls/x509.h>
#include <mbedtls/x509_crt.h>

#include <algorithm>

#include "controller/Problems.hpp"
#include "storage/DeviceKey.hpp"
#include "storage/Sd.hpp"

namespace network::certificate_files {

namespace {

using storage::device_key::DeviceKey;
using storage::device_key::UnsealResult;
using storage::sd::Sd;

/**
 * Function used to read a file from the SD card
 *
 * @return false if the file exists but can't be read
 */
bool readFile(const Files& files, const char* path, std::string& content,
              bool& found, size_t max_size = MAX_FILE_SIZE) {
  found = Sd::available() && Sd::exists(path);
  if (!found) return true;
  if (!Sd::readFile(path, content, max_size)) {
    controller::problems::report(
        files.component, "Failed to read %s, at most %u bytes are supported",
        path, static_cast<unsigned>(max_size));
    return false;
  }
  return true;
}

/**
 * Function used to encrypt the key with the device key and to write it to
 * the card. It is read back and decrypted, so a key that can't be used is
 * never kept in place of a working one.
 */
bool writeSealedKey(const Files& files, const std::string& key_pem) {
  std::string sealed;
  if (!DeviceKey::seal(key_pem, sealed) ||
      !Sd::writeFile(files.sealed_key, sealed)) {
    return false;
  }
  std::string written;
  std::string check;
  bool verified = Sd::readFile(files.sealed_key, written, sealed.length()) &&
                  DeviceKey::unseal(written, check) == UnsealResult::SUCCESS &&
                  check == key_pem;
  wipe(check);
  return verified;
}

/**
 * Function used to replace an unencrypted key copied onto the card with the
 * encrypted one
 */
void sealKeyFile(const Files& files, const std::string& key_pem) {
  if (!writeSealedKey(files, key_pem)) {
    Serial.printf("%s: Failed to encrypt %s, it stays unencrypted\r\n",
                  files.component, files.key);
    return;
  }
  if (!Sd::wipeFile(files.key)) {
    Serial.printf("%s: Failed to remove the unencrypted %s\r\n",
                  files.component, files.key);
    return;
  }
  Serial.printf("%s: Encrypted %s to %s and removed the unencrypted key\r\n",
                files.component, files.key, files.sealed_key);
}

/**
 * Function used to decrypt a key encrypted on an earlier boot or by the
 * import
 */
bool unsealKey(const Files& files, const std::string& sealed,
               std::string& key_pem) {
  switch (DeviceKey::unseal(sealed, key_pem)) {
    case UnsealResult::SUCCESS:
      return true;
    case UnsealResult::INVALID_FORMAT:
      controller::problems::report(
          files.component, "%s is no encrypted key file", files.sealed_key);
      return false;
    default:
      // Without the device key, e.g. after erasing the flash, or for a key
      // encrypted by another device
      controller::problems::report(
          files.component,
          "%s can't be decrypted by this device or was changed, import the "
          "certificate again or place the unencrypted key as %s",
          files.sealed_key, files.key);
      return false;
  }
}

/**
 * Function used to bring pasted PEM into the form of a file: Windows line
 * breaks and surrounding whitespace removed, ending with a line break
 */
std::string normalize(const std::string& pem) {
  std::string text;
  text.reserve(pem.length() + 1);
  for (char c : pem) {
    if (c != '\r') text += c;
  }
  size_t start = text.find_first_not_of(" \t\n");
  if (start == std::string::npos) return "";
  size_t end = text.find_last_not_of(" \t\n");
  text = text.substr(start, end - start + 1);
  text += '\n';
  return text;
}

std::string formatTime(const mbedtls_x509_time& time) {
  char text[24];
  snprintf(text, sizeof(text), "%04d-%02d-%02d %02d:%02d", time.year, time.mon,
           time.day, time.hour, time.min);
  return text;
}

/**
 * Function used to list the host names and IP addresses the certificate is
 * issued for
 */
void addNames(const mbedtls_x509_crt& crt, JsonArray names) {
  for (const mbedtls_x509_sequence* entry = &crt.subject_alt_names;
       entry != nullptr && entry->buf.p != nullptr; entry = entry->next) {
    mbedtls_x509_subject_alternative_name san = {};
    if (mbedtls_x509_parse_subject_alt_name(&entry->buf, &san) != 0) continue;
    const mbedtls_x509_buf& value = san.san.unstructured_name;
    if (san.type == MBEDTLS_X509_SAN_DNS_NAME) {
      names.add(std::string(reinterpret_cast<const char*>(value.p), value.len));
    } else if (san.type == MBEDTLS_X509_SAN_IP_ADDRESS && value.len == 4) {
      char address[16];
      snprintf(address, sizeof(address), "%u.%u.%u.%u", value.p[0], value.p[1],
               value.p[2], value.p[3]);
      names.add(address);
    }
    mbedtls_x509_free_subject_alt_name(&san);
  }
}

}  // namespace

void wipe(std::string& text) {
  std::fill(text.begin(), text.end(), '\0');
  text.clear();
}

bool validCertificate(const std::string& pem) {
  mbedtls_x509_crt crt;
  mbedtls_x509_crt_init(&crt);
  // Parses all certificates, e.g. a certificate with its chain, and fails
  // if one of them is invalid
  bool ok = mbedtls_x509_crt_parse(
                &crt, reinterpret_cast<const unsigned char*>(pem.c_str()),
                pem.length() + 1) == 0;
  mbedtls_x509_crt_free(&crt);
  return ok;
}

bool validKeyPair(const std::string& certificate_pem,
                  const std::string& key_pem) {
  mbedtls_x509_crt crt;
  mbedtls_x509_crt_init(&crt);
  mbedtls_pk_context key;
  mbedtls_pk_init(&key);
  bool ok =
      mbedtls_x509_crt_parse(
          &crt, reinterpret_cast<const unsigned char*>(certificate_pem.c_str()),
          certificate_pem.length() + 1) == 0 &&
      mbedtls_pk_parse_key(
          &key, reinterpret_cast<const unsigned char*>(key_pem.c_str()),
          key_pem.length() + 1, nullptr, 0) == 0 &&
      mbedtls_pk_check_pair(&crt.pk, &key) == 0;
  mbedtls_pk_free(&key);
  mbedtls_x509_crt_free(&crt);
  return ok;
}

bool load(const Files& files, std::string& certificate_pem,
          std::string& key_pem, bool& found) {
  bool certificate_found = false;
  if (!readFile(files, files.certificate, certificate_pem, certificate_found)) {
    found = true;
    return false;
  }
  if (!files.key) {
    found = certificate_found;
    if (found && !validCertificate(certificate_pem)) {
      controller::problems::report(
          files.component, "%s is no valid PEM certificate", files.certificate);
      return false;
    }
    return true;
  }

  bool key_found = false;
  bool sealed_key_found = false;
  std::string sealed_key;
  // An unencrypted key replaces the encrypted one, e.g. a renewed key
  bool read = readFile(files, files.key, key_pem, key_found) &&
              (key_found || readFile(files, files.sealed_key, sealed_key,
                                     sealed_key_found, MAX_SEALED_FILE_SIZE));
  found = certificate_found || key_found || sealed_key_found;
  if (!read) return false;
  if (certificate_found != (key_found || sealed_key_found)) {
    controller::problems::report(files.component,
                                 "%s and %s are only used together",
                                 files.certificate, files.key);
    wipe(key_pem);
    return false;
  }
  if (!certificate_found) return true;
  if (sealed_key_found && !unsealKey(files, sealed_key, key_pem)) {
    return false;
  }
  if (!validKeyPair(certificate_pem, key_pem)) {
    controller::problems::report(
        files.component,
        "%s and its key are invalid or don't belong together, password "
        "protected keys are not supported",
        files.certificate);
    wipe(key_pem);
    return false;
  }
  if (key_found) sealKeyFile(files, key_pem);
  return true;
}

bool import(const Files& files, const std::string& certificate_text,
            const std::string& key_text, std::string& error) {
  if (!Sd::available()) {
    error = "The certificates are kept on the SD card, insert one first";
    return false;
  }
  std::string certificate_pem = normalize(certificate_text);
  std::string key_pem = normalize(key_text);
  bool ok = false;
  if (certificate_pem.empty()) {
    error = "Paste the certificate";
  } else if (certificate_pem.length() > MAX_FILE_SIZE ||
             key_pem.length() > MAX_FILE_SIZE) {
    error = "At most " + std::to_string(MAX_FILE_SIZE) +
            " characters are supported";
  } else if (certificate_pem.find("-----BEGIN CERTIFICATE-----") ==
                 std::string::npos ||
             !validCertificate(certificate_pem)) {
    error =
        "This is no valid certificate, paste it in PEM format including the "
        "-----BEGIN CERTIFICATE----- and -----END CERTIFICATE----- lines";
  } else if (!files.key && !key_pem.empty()) {
    error = "Only a certificate is needed here, no key";
  } else if (files.key && key_pem.empty()) {
    error = "Paste the private key of the certificate";
  } else if (files.key && key_pem.find("ENCRYPTED") != std::string::npos) {
    error =
        "Password protected keys are not supported, remove the password "
        "first, e.g. with openssl pkey -in key.pem -out plain.pem";
  } else if (files.key && !validKeyPair(certificate_pem, key_pem)) {
    error =
        "The key is invalid or doesn't belong to the certificate, the key of "
        "the first certificate is needed";
  } else {
    ok = true;
  }
  if (!ok) {
    wipe(key_pem);
    return false;
  }

  Sd::createDirectory(files.directory);
  if (files.key) {
    bool sealed = writeSealedKey(files, key_pem);
    wipe(key_pem);
    if (!sealed) {
      error = std::string("Failed to write the encrypted key to ") +
              files.sealed_key;
      return false;
    }
    // An unencrypted key on the card would replace the imported one
    if (Sd::exists(files.key) && !Sd::wipeFile(files.key)) {
      error = std::string("Failed to remove the older ") + files.key;
      return false;
    }
  }
  if (!Sd::writeFile(files.certificate, certificate_pem)) {
    error = std::string("Failed to write ") + files.certificate;
    return false;
  }
  Serial.printf("%s: Imported %s%s\r\n", files.component, files.certificate,
                files.key ? " and its encrypted key" : "");
  return true;
}

bool remove(const Files& files) {
  if (!Sd::available()) return false;
  bool ok = Sd::removeFile(files.certificate);
  // Overwritten, as they held the private key
  if (files.key) {
    if (Sd::exists(files.key)) ok = Sd::wipeFile(files.key) && ok;
    if (Sd::exists(files.sealed_key)) ok = Sd::wipeFile(files.sealed_key) && ok;
  }
  if (ok)
    Serial.printf("%s: Removed %s\r\n", files.component, files.certificate);
  return ok;
}

void describe(const Files& files, JsonObject info) {
  bool available = Sd::available();
  std::string pem;
  bool present = available && Sd::exists(files.certificate) &&
                 Sd::readFile(files.certificate, pem, MAX_FILE_SIZE);
  info["present"] = present;
  if (files.key) {
    info["key"] =
        available && (Sd::exists(files.sealed_key) || Sd::exists(files.key));
  }
  if (!present) return;

  mbedtls_x509_crt crt;
  mbedtls_x509_crt_init(&crt);
  int result = mbedtls_x509_crt_parse(
      &crt, reinterpret_cast<const unsigned char*>(pem.c_str()),
      pem.length() + 1);
  info["valid"] = result == 0;
  if (result == 0) {
    char name[256];
    if (mbedtls_x509_dn_gets(name, sizeof(name), &crt.subject) > 0) {
      info["subject"] = name;
    }
    if (mbedtls_x509_dn_gets(name, sizeof(name), &crt.issuer) > 0) {
      info["issuer"] = name;
    }
    info["valid_from"] = formatTime(crt.valid_from);
    info["valid_until"] = formatTime(crt.valid_to);
    addNames(crt, info["names"].to<JsonArray>());
    size_t count = 0;
    for (const mbedtls_x509_crt* c = &crt; c != nullptr && c->raw.p != nullptr;
         c = c->next) {
      count++;
    }
    info["count"] = count;
  }
  mbedtls_x509_crt_free(&crt);
}

}  // namespace network::certificate_files
