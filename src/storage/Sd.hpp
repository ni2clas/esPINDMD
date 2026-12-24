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

#ifndef DISABLE_FS_H_WARNING
#define DISABLE_FS_H_WARNING  // Disable warning for type File not defined.
#endif                        // DISABLE_FS_H_WARNING

#include <AnimatedGIF.h>
#include <SPI.h>
#include <SdFat.h>

#include <functional>
#include <memory>
#include <string>

#include "controller/RecursiveMutex.hpp"

namespace storage::sd {

// Default pins, also tried if the configured ones fail
#ifdef ESPINDMD_BOARD_WAVESHARE_RGB_MATRIX
// TF card slot of the Waveshare ESP32-S3-RGB-Matrix in SPI mode: D0 is
// MISO, CMD is MOSI and D3 is CS
constexpr uint8_t DEFAULT_PIN_MISO = 17;
constexpr uint8_t DEFAULT_PIN_MOSI = 44;
constexpr uint8_t DEFAULT_PIN_CLK = 1;
constexpr uint8_t DEFAULT_PIN_CS = 14;
#else
// The SPI pins of the board
constexpr uint8_t DEFAULT_PIN_MISO = MISO;
constexpr uint8_t DEFAULT_PIN_MOSI = MOSI;
constexpr uint8_t DEFAULT_PIN_CLK = SCK;
constexpr uint8_t DEFAULT_PIN_CS = SS;
#endif
inline uint8_t pins_miso = DEFAULT_PIN_MISO;
inline uint8_t pins_mosi = DEFAULT_PIN_MOSI;
inline uint8_t pins_clk = DEFAULT_PIN_CLK;
inline uint8_t pins_cs = DEFAULT_PIN_CS;
// SPI clock of the card in MHz, one of SD_SPEED_OPTIONS. The ESP32-S3 divides
// its 80 MHz APB clock, so these are the speeds it can run exactly, up to
// the 25 MHz of the SPI mode of SD cards.
constexpr uint8_t DEFAULT_SPEED_MHZ = 4;
inline uint8_t speed_mhz = DEFAULT_SPEED_MHZ;

// Titles of the problems shown in the web interface
constexpr const char* PROBLEM = "SD card";
constexpr const char* INDEX_PROBLEM = "GIF index";

// Play the GIFs in random order instead of the order of the index
inline bool play_random = true;

// Maximum length of a FAT file name including the terminator
constexpr size_t MAX_FILENAME_LENGTH = 256;
// Directory containing the GIF files, including all sub directories
constexpr const char* GIF_ROOT_PATH = "/gif";
// Index of all GIF files, kept outside of the GIF directory so writing it
// does not change the signature of the GIF directory
constexpr const char* INDEX_PATH = "/.gifindex";
constexpr const char* INDEX_TMP_PATH = "/.gifindex.tmp";
// Location of the index in previous versions, removed when indexing
constexpr const char* LEGACY_INDEX_PATH = "/gif/.index";
constexpr const char* LEGACY_INDEX_TMP_PATH = "/gif/.index.tmp";
// Every path is stored as a fixed size record, so the n-th path is found
// with a single seek. The first record is the header of the index.
constexpr size_t INDEX_RECORD_LENGTH = 256;
// Identifies an index with a header, change it if the format changes
constexpr char INDEX_MAGIC[8] = {'E', 'S', 'P', 'I', 'D', 'X', '0', '2'};
// Number of recently played GIFs that are not picked again randomly
constexpr size_t RECENT_COUNT = 16;

/**
 * Signature of the GIF directory, built from the directory entries of all
 * files and sub directories. Used to detect whether the index needs to be
 * rebuilt. The file names are not part of it, as reading the long file
 * name of every entry is slow, so a file renamed in place is not detected.
 */
struct IndexSignature {
  uint32_t entries = 0;
  // FNV-1a hash
  uint32_t hash = 2166136261u;

  void add(FsFile& entry);
  bool operator==(const IndexSignature& other) const {
    return entries == other.entries && hash == other.hash;
  }
};

/**
 * Header stored in the first record of the index
 */
struct IndexHeader {
  char magic[sizeof(INDEX_MAGIC)];
  IndexSignature signature;
};
static_assert(sizeof(IndexHeader) <= INDEX_RECORD_LENGTH,
              "The index header has to fit into a single record");

/**
 * Iterates over all GIF files of a directory and its sub directories,
 * hidden files (starting with a dot) are skipped. Used to build the index.
 */
class SequentialIterator {
 private:
  FsFile _dir;
  String _path;
  bool _is_open = false;
  std::unique_ptr<SequentialIterator> _child;

 public:
  explicit SequentialIterator(const String& path);
  bool next(String& file_path);
};

using IndexProgress = std::function<void(uint32_t count)>;

/**
 * Index of all GIF files on the SD card, used to pick the next GIF either
 * in order or randomly without keeping a list of all files in memory
 */
class GifIndex {
 private:
  FsFile _file;
  uint32_t _count = 0;
  uint32_t _position = 0;
  // Ring buffer of recently played records
  uint32_t _recent[RECENT_COUNT];
  size_t _recent_size = 0;
  size_t _recent_next = 0;

  bool read(uint32_t record, String& path);
  bool recentlyPlayed(uint32_t record) const;
  void remember(uint32_t record);

 public:
  static bool readSignature(IndexSignature& signature);
  static IndexSignature scan();
  static bool upToDate();
  static bool build(const IndexProgress& progress);
  bool open();
  uint32_t count() const;
  bool next(String& path);
  void rewind();
};

// Global instances of sd card component objects
// Needed because of a limitation of the AnimationGIF library
inline SdFs sd;
inline FsFile file;
// Whether a SD card was found
inline bool mounted = false;
// SPI clock the card runs at in MHz, the setting may have changed since or
// failed, 0 without a card
inline uint8_t mounted_speed_mhz = 0;

/**
 * Class used for initialization and low level access to
 * files on the SD Card. The device keeps running without a SD card,
 * only the GIF playback is not available then.
 */
class Sd {
 private:
  GifIndex _index;
  // Whether the default pins of the board were used as a fallback
  bool _default_pins = false;

 public:
  bool begin();
  bool restoreWorkingPins();
  bool indexGifs(const IndexProgress& progress);
  uint32_t gifCount() const;
  // The card is read by the renderer and written by the system task, e.g.
  // when saving the configuration. SdFat is not thread safe, sequences of
  // operations lock the card, the helpers below lock it themselves.
  //
  // With a dedicated SPI bus, SdFat keeps the bus transaction open between
  // operations, which holds the mutex of the SPI bus. A mutex has to be
  // released by the task that took it, so the outermost lock ends the
  // transaction when it is released.
  class Lock {
   public:
    Lock();
    ~Lock();
    Lock(const Lock&) = delete;
    Lock& operator=(const Lock&) = delete;
  };
  static controller::RecursiveMutex& mutex();
  static bool available();
  static bool openFile(const char* filename, FsFile& file);
  static bool openFileForWrite(const char* filename, FsFile& file);
  static bool closeFile(FsFile& file);
  static bool exists(const char* filename);
  static bool replaceFile(const char* source, const char* target);
  // Creates the directory including its parents, true if it exists
  static bool createDirectory(const char* path);
  // Reads a small text file, false if it is missing, unreadable or larger
  // than max_size
  static bool readFile(const char* filename, std::string& content,
                       size_t max_size);
  // Writes the file using a temporary file, so it is replaced completely or
  // not at all
  static bool writeFile(const char* filename, const std::string& content);
  // Overwrites the file with zeros before removing it, so its content is
  // not left in the free space of the file system. The card itself may
  // still keep copies in blocks it remapped for wear leveling.
  static bool wipeFile(const char* filename);
  // Removes the file, true if it is gone or never existed
  static bool removeFile(const char* filename);
  // Writes the file only if it does not exist yet, e.g. a readme
  static bool writeFileIfMissing(const char* filename, const char* content);
  void resetIterator();
  bool next(String& filename);
  // Static functions for use with the AnimatedGIF library
  static void* openGifFile(const char* fname, int32_t* pSize);
  static void closeGifFile(void* pHandle);
  static int32_t readGifFile(GIFFILE* pFile, uint8_t* pBuf, int32_t iLen);
  static int32_t seekGifFile(GIFFILE* pFile, int32_t iPosition);
};

}  // namespace storage::sd
