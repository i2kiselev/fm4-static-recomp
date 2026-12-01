// Copyright (c) 2026, i2kiselev
// BSD 3-Clause License: see LICENSE in the repository root.
#pragma once

// A 32-byte secret kept in a file (identity.key, circle.key), protected with Windows DPAPI for this Windows user:
// a copy of the file is useless on another PC or account. The file is "FM4K" then the DPAPI blob. A file holding the
// bare 32 bytes (made before protection) is read once and saved protected, so a friend code never changes. A
// missing file gets a new random secret. Elsewhere than Windows the file holds the bare secret.

#include <filesystem>
#include <optional>
#include <string>

#include "online/friend_notes.h"

namespace fm4_static_recomp::online {

std::optional<Key32> LoadOrMakeSecret(const std::filesystem::path& file);

// A key backup for moving PCs (DPAPI keys don't move): identity.key and circle.key of config_dir sealed with a key
// from the password (Argon2id, 64 MiB, 3 passes), in `file`: "FM4B1", salt (16), nonce (24), sealed seeds + tag.
// Restore writes both keys back, protected for this PC; the game needs a restart to use them.
bool WriteKeyBackup(const std::filesystem::path& config_dir, const std::string& password, const std::filesystem::path& file);
bool RestoreKeyBackup(const std::filesystem::path& config_dir, const std::string& password, const std::filesystem::path& file);
// Where the backup goes: the user's Documents folder, "FM4 online key backup.fm4key".
std::filesystem::path DefaultBackupPath();

}  // namespace fm4_static_recomp::online
