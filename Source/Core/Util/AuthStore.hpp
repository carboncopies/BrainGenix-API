#pragma once

// Where the API keeps its users and its token signing key, and how passwords
// are checked.
//
// Shared store (the normal setup on a machine where several people start the
// API): the folder /etc/BrainGenix/API/ (or $BRAINGENIX_API_AUTH_DIR), made
// with `sudo Tools/ManageUsers.py init-shared`. It holds users.json and
// jwt_secret, owned by root and readable by one group (default "users"), so
// an API started from anyone's checkout by anyone in that group uses the same
// users and the same key. If that folder exists, the API uses only it: no
// fallback to the files below.
//
// Checkout store (when the shared folder doesn't exist, e.g. on a laptop):
// Config/users.local.json (not in git), made with Tools/ManageUsers.py. If it
// doesn't exist yet, the API falls back to the users.json that is tracked in
// git (with a warning), so existing setups keep working.
//
// Passwords: an entry has "password_hash" in the form
//   pbkdf2-sha256$<iterations>$<base64 salt>$<base64 hash>
// (PBKDF2-HMAC-SHA256, as Python's hashlib.pbkdf2_hmac makes it). An entry
// with only a plain-text "password" still works but is logged as a warning.
//
// Signing key: 32 random bytes. In the shared store it is made by
// init-shared; in a checkout, Config/jwt_secret.local is made on first start,
// readable only by the API's user. Replacing it signs everyone out (their
// tokens stop verifying).

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <mutex>
#include <sstream>
#include <string>
#include <vector>

#include <sys/stat.h>
#include <fcntl.h>
#include <unistd.h>

#include <nlohmann/json.hpp>
#include <openssl/crypto.h>
#include <openssl/evp.h>
#include <openssl/rand.h>

namespace AuthStore {

inline const std::string kConfigDir = "../Source/Core/Config/";
inline const std::string kUsersLocal = kConfigDir + "users.local.json";
inline const std::string kUsersRepo = kConfigDir + "users.json";
inline const std::string kSecretFile = kConfigDir + "jwt_secret.local";
inline const std::string kDefaultSharedDir = "/etc/BrainGenix/API";

// The shared folder, or "" if there is none (then the checkout store is used).
// Decided once, at the first call.
inline const std::string& SharedDir() {
    static const std::string Dir = [] {
        const char* Env = std::getenv("BRAINGENIX_API_AUTH_DIR");
        std::string D = (Env && *Env) ? Env : kDefaultSharedDir;
        while (D.size() > 1 && D.back() == '/') {
            D.pop_back();
        }
        struct stat St;
        if (stat(D.c_str(), &St) == 0 && S_ISDIR(St.st_mode)) {
            return D + "/";
        }
        if (Env && *Env) {
            std::cerr << "[Auth] Fatal: BRAINGENIX_API_AUTH_DIR is " << Env << ", which is not a folder\n";
            std::exit(1);
        }
        return std::string();
    }();
    return Dir;
}

inline std::string UsersFile() {
    return SharedDir().empty() ? kUsersLocal : SharedDir() + "users.json";
}

inline std::string SecretFile() {
    return SharedDir().empty() ? kSecretFile : SharedDir() + "jwt_secret";
}

// Reads the user database. Returns false if no usable file was found;
// _Source tells which file was read (or tried).
inline bool LoadUsers(nlohmann::json& _Users, std::string& _Source) {
    std::vector<std::string> Paths{UsersFile()};
    if (SharedDir().empty()) {
        Paths.push_back(kUsersRepo);
    }
    for (const std::string& Path : Paths) {
        std::ifstream File(Path);
        _Source = Path;
        if (!File) {
            continue;
        }
        _Users = nlohmann::json::parse(File, nullptr, false);
        if (_Users.is_discarded() || !_Users.is_object()) {
            std::cerr << "[Auth] " << Path << " is not a valid users file\n";
            return false;
        }
        if (Path == kUsersRepo) {
            static std::atomic<bool> Warned{false};
            if (!Warned.exchange(true)) {
                std::cerr << "[Auth] Warning: using " << kUsersRepo << " from the repository. Create "
                          << kUsersLocal << " with Tools/ManageUsers.py and give users new passwords.\n";
            }
        }
        return true;
    }
    if (!SharedDir().empty()) {
        std::cerr << "[Auth] Unable to read " << UsersFile() << ": is the OS account running the API in the "
                  << "group that owns " << SharedDir() << "? (see Docs/API.md, \"Users, roles and passwords\")\n";
    }
    return false;
}

namespace detail {

inline bool Base64Decode(const std::string& _In, std::vector<unsigned char>& _Out) {
    if (_In.empty() || _In.size() % 4 != 0) {
        return false;
    }
    _Out.resize(_In.size() / 4 * 3);
    int Len = EVP_DecodeBlock(_Out.data(), reinterpret_cast<const unsigned char*>(_In.data()), int(_In.size()));
    if (Len < 0) {
        return false;
    }
    // EVP_DecodeBlock counts '=' padding as zero bytes; drop them.
    size_t Pad = 0;
    for (size_t i = _In.size(); i > 0 && _In[i - 1] == '='; --i) {
        Pad++;
    }
    _Out.resize(size_t(Len) - Pad);
    return true;
}

inline bool ConstantTimeEqual(const void* _A, size_t _ALen, const void* _B, size_t _BLen) {
    if (_ALen != _BLen) {
        return false;
    }
    return CRYPTO_memcmp(_A, _B, _ALen) == 0;
}

} // namespace detail

// True if _Password matches the user entry. Sets _Plaintext if the entry
// stores the password in plain text.
inline bool VerifyPassword(const nlohmann::json& _Entry, const std::string& _Password, bool& _Plaintext) {
    _Plaintext = false;
    if (!_Entry.is_object()) {
        return false;
    }
    if (_Entry.contains("password_hash") && _Entry["password_hash"].is_string()) {
        // pbkdf2-sha256$<iterations>$<salt>$<hash>
        std::string Stored = _Entry["password_hash"].get<std::string>();
        std::vector<std::string> Parts;
        std::stringstream SS(Stored);
        std::string Part;
        while (std::getline(SS, Part, '$')) {
            Parts.push_back(Part);
        }
        if (Parts.size() != 4 || Parts[0] != "pbkdf2-sha256") {
            return false;
        }
        long Iterations = 0;
        try {
            Iterations = std::stol(Parts[1]);
        } catch (...) {
            return false;
        }
        std::vector<unsigned char> Salt, Expected;
        if (Iterations < 1000 || Iterations > 10000000 || !detail::Base64Decode(Parts[2], Salt)
            || !detail::Base64Decode(Parts[3], Expected) || Expected.empty() || Expected.size() > 64) {
            return false;
        }
        std::vector<unsigned char> Got(Expected.size());
        if (PKCS5_PBKDF2_HMAC(_Password.data(), int(_Password.size()), Salt.data(), int(Salt.size()),
                              int(Iterations), EVP_sha256(), int(Got.size()), Got.data()) != 1) {
            return false;
        }
        return detail::ConstantTimeEqual(Got.data(), Got.size(), Expected.data(), Expected.size());
    }
    if (_Entry.contains("password") && _Entry["password"].is_string()) {
        _Plaintext = true;
        std::string Stored = _Entry["password"].get<std::string>();
        return detail::ConstantTimeEqual(Stored.data(), Stored.size(), _Password.data(), _Password.size());
    }
    return false;
}

// The token signing key: read from SecretFile(). In a checkout it is made and
// stored there on first use; the shared key is made only by
// `ManageUsers.py init-shared`. Exits the process if no key can be had, rather
// than fall back to a known one. Also reports, once, which store is used.
inline const std::string& SigningKey() {
    static std::once_flag Once;
    static std::string Key;
    std::call_once(Once, [] {
        const std::string Path = SecretFile();
        std::cerr << "[Auth] Users and signing key: "
                  << (SharedDir().empty() ? "this checkout's " + kConfigDir : "shared folder " + SharedDir()) << "\n";
        std::ifstream In(Path, std::ios::binary);
        if (In) {
            std::stringstream Buffer;
            Buffer << In.rdbuf();
            Key = Buffer.str();
        }
        if (Key.size() >= 32) {
            nlohmann::json Users;
            std::string Source;
            if (!LoadUsers(Users, Source)) {
                std::cerr << "[Auth] Warning: no usable users file (" << Source << "); nobody can log in\n";
            }
            return;
        }
        if (!SharedDir().empty()) {
            std::cerr << "[Auth] Fatal: unable to read the signing key " << Path << ". Either the OS account "
                      << "running the API is not in the group that owns " << SharedDir() << ", or the key was "
                      << "never made (sudo Tools/ManageUsers.py init-shared).\n";
            std::exit(1);
        }
        unsigned char Random[32];
        if (RAND_bytes(Random, sizeof(Random)) != 1) {
            std::cerr << "[Auth] Fatal: unable to make a random token signing key\n";
            std::exit(1);
        }
        Key.assign(reinterpret_cast<const char*>(Random), sizeof(Random));
        int FD = open(Path.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0600);
        if (FD < 0 || write(FD, Key.data(), Key.size()) != ssize_t(Key.size())) {
            std::cerr << "[Auth] Warning: unable to store the token signing key in " << Path
                      << "; tokens will stop working when the API restarts\n";
        }
        if (FD >= 0) {
            close(FD);
        }
        std::cerr << "[Auth] Made a new token signing key in " << Path << "\n";
    });
    return Key;
}

} // namespace AuthStore
