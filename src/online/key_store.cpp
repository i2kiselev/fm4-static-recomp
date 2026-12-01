// Copyright (c) 2026, i2kiselev
// BSD 3-Clause License: see LICENSE in the repository root.
#include "online/key_store.h"

#include <fstream>
#include <iterator>
#include <vector>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <dpapi.h>
#include <shlobj.h>
#endif

#include <cstdlib>

extern "C" {
#include <monocypher.h>
}

namespace fm4_static_recomp::online {
namespace {

constexpr char kMagic[4] = {'F', 'M', '4', 'K'};

std::vector<uint8_t> ReadAll(const std::filesystem::path& file) {
  std::ifstream in(file, std::ios::binary);
  return std::vector<uint8_t>(std::istreambuf_iterator<char>(in), {});
}

bool Save(const std::filesystem::path& file, const Key32& secret) {
  std::vector<uint8_t> data;
#ifdef _WIN32
  DATA_BLOB plain{32, const_cast<BYTE*>(secret.data())}, sealed{};
  if (!CryptProtectData(&plain, L"FM4 online key", nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &sealed)) {
    return false;
  }
  data.assign(kMagic, kMagic + 4);
  data.insert(data.end(), sealed.pbData, sealed.pbData + sealed.cbData);
  LocalFree(sealed.pbData);
#else
  data.assign(secret.begin(), secret.end());
#endif
  std::error_code ec;
  std::filesystem::create_directories(file.parent_path(), ec);
  const auto temp = std::filesystem::path(file).concat(".new");
  {
    std::ofstream out(temp, std::ios::binary | std::ios::trunc);
    if (!out.write(reinterpret_cast<const char*>(data.data()), std::streamsize(data.size()))) return false;
  }
  std::filesystem::rename(temp, file, ec);  // never a half-written key file
  return !ec;
}

Key32 PasswordKey(const std::string& password, const uint8_t salt[16]) {
  Key32 key{};
  const crypto_argon2_config config{CRYPTO_ARGON2_ID, 65536, 3, 1};  // 64 MiB, 3 passes
  void* work = std::malloc(size_t(config.nb_blocks) * 1024);
  if (!work) return key;
  const crypto_argon2_inputs inputs{reinterpret_cast<const uint8_t*>(password.data()), salt,
                                    uint32_t(password.size()), 16};
  crypto_argon2(key.data(), 32, work, config, inputs, crypto_argon2_no_extras);
  std::free(work);
  return key;
}

}  // namespace

bool WriteKeyBackup(const std::filesystem::path& config_dir, const std::string& password, const std::filesystem::path& file) {
  const auto id = LoadOrMakeSecret(config_dir / "identity.key");
  const auto circle = LoadOrMakeSecret(config_dir / "circle.key");
  if (!id || !circle || password.size() < 8) return false;
  uint8_t salt[16];
  std::array<uint8_t, 24> nonce{};
  SecureRandom(salt, sizeof(salt));
  SecureRandom(nonce.data(), nonce.size());
  Bytes plain(id->begin(), id->end());
  plain.insert(plain.end(), circle->begin(), circle->end());
  Key32 key = PasswordKey(password, salt);
  const Bytes sealed = SealWith(key, nonce, plain);
  crypto_wipe(key.data(), key.size());
  crypto_wipe(plain.data(), plain.size());
  Bytes out = {'F', 'M', '4', 'B', '1'};
  out.insert(out.end(), salt, salt + 16);
  out.insert(out.end(), nonce.begin(), nonce.end());
  out.insert(out.end(), sealed.begin(), sealed.end());
  std::ofstream f(file, std::ios::binary | std::ios::trunc);
  return bool(f.write(reinterpret_cast<const char*>(out.data()), std::streamsize(out.size())));
}

bool RestoreKeyBackup(const std::filesystem::path& config_dir, const std::string& password, const std::filesystem::path& file) {
  const std::vector<uint8_t> data = ReadAll(file);
  if (data.size() != 5 + 16 + 24 + 64 + 16 || !std::equal(data.begin(), data.begin() + 5, "FM4B1")) return false;
  std::array<uint8_t, 24> nonce{};
  std::copy(data.begin() + 21, data.begin() + 45, nonce.begin());
  Key32 key = PasswordKey(password, data.data() + 5);
  auto plain = OpenWith(key, nonce, Bytes(data.begin() + 45, data.end()));
  crypto_wipe(key.data(), key.size());
  if (!plain || plain->size() != 64) return false;  // the wrong password, or a damaged file
  Key32 id{}, circle{};
  std::copy(plain->begin(), plain->begin() + 32, id.begin());
  std::copy(plain->begin() + 32, plain->end(), circle.begin());
  crypto_wipe(plain->data(), plain->size());
  return Save(config_dir / "identity.key", id) && Save(config_dir / "circle.key", circle);
}

std::filesystem::path DefaultBackupPath() {
#ifdef _WIN32
  PWSTR docs = nullptr;
  std::filesystem::path base;
  if (SHGetKnownFolderPath(FOLDERID_Documents, 0, nullptr, &docs) == S_OK) base = docs;
  if (docs) CoTaskMemFree(docs);
  if (!base.empty()) return base / "FM4 online key backup.fm4key";
#endif
  return std::filesystem::path("FM4 online key backup.fm4key");
}

std::optional<Key32> LoadOrMakeSecret(const std::filesystem::path& file) {
  const std::vector<uint8_t> data = ReadAll(file);
  Key32 secret{};
#ifdef _WIN32
  if (data.size() > 4 && std::equal(kMagic, kMagic + 4, data.begin())) {
    DATA_BLOB sealed{DWORD(data.size() - 4), const_cast<BYTE*>(data.data() + 4)}, plain{};
    if (!CryptUnprotectData(&sealed, nullptr, nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &plain)) {
      return std::nullopt;  // another PC's or account's key: never replaced silently
    }
    const bool ok = plain.cbData == 32;
    if (ok) std::copy(plain.pbData, plain.pbData + 32, secret.begin());
    SecureZeroMemory(plain.pbData, plain.cbData);
    LocalFree(plain.pbData);
    if (!ok) return std::nullopt;
    return secret;
  }
#endif
  if (data.size() == 32) {  // the bare secret (made before protection): kept, and saved protected
    std::copy(data.begin(), data.end(), secret.begin());
#ifdef _WIN32
    Save(file, secret);
#endif
    return secret;
  }
  if (!data.empty()) return std::nullopt;  // something else: leave it alone
  SecureRandom(secret.data(), secret.size());
  if (!Save(file, secret)) return std::nullopt;
  return secret;
}

}  // namespace fm4_static_recomp::online
