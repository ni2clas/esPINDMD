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

#include <ArduinoJson.h>

#include <string>

namespace network::certificate_files {

// Largest certificate or key file, e.g. a certificate with its chain
constexpr size_t MAX_FILE_SIZE = 16384;
// An encrypted key carries a header, the nonce and the tag
constexpr size_t MAX_SEALED_FILE_SIZE = MAX_FILE_SIZE + 64;

/**
 * Certificates in PEM format on the SD card, with the private key of the
 * first one if they need one. Keys are encrypted with the device key: an
 * unencrypted key copied onto the card is replaced by the encrypted one on
 * the next boot, a key imported in the web interface is only ever written
 * encrypted.
 */
struct Files {
  // Logged and shown with problems, e.g. "MQTT"
  const char* component;
  const char* directory;
  const char* certificate;
  // nullptr for certificates without a key, e.g. a CA
  const char* key;
  const char* sealed_key;
};

/**
 * Function used to read the certificate and its key, the key is decrypted
 * or, if it was copied onto the card unencrypted, encrypted on the card.
 * Problems are reported with the title of the component.
 *
 * @param found Set if a certificate or a key is on the card
 * @return false if they are on the card but can't be used
 */
bool load(const Files& files, std::string& certificate_pem,
          std::string& key_pem, bool& found);

// Whether the PEM holds one or more valid certificates
bool validCertificate(const std::string& pem);
// Whether the key is valid and belongs to the first certificate
bool validKeyPair(const std::string& certificate_pem,
                  const std::string& key_pem);

/**
 * Function used to write pasted certificates to the card, the key, if the
 * files need one, encrypted. Needs the Wi-Fi to be started, see DeviceKey.
 *
 * @param error Why the certificate can't be imported
 */
bool import(const Files& files, const std::string& certificate_pem,
            const std::string& key_pem, std::string& error);
// Deletes the certificate and the key from the card
bool remove(const Files& files);
// Adds whether the files are on the card, and of the first certificate its
// subject, issuer, names, validity and the number of certificates
void describe(const Files& files, JsonObject info);

// Overwrites a string holding a key before clearing it
void wipe(std::string& text);

}  // namespace network::certificate_files
