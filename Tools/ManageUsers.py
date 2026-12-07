#!/usr/bin/env python3
"""
Manage the users of a BrainGenix API installation.

Users are kept in Source/Core/Config/users.local.json (not in git), with
passwords stored as salted PBKDF2-SHA256 hashes. The API reads that file at
each login, so changes take effect without restarting the API.

Run this as the OS user that runs the API, so the API can read the file.

  ManageUsers.py list
  ManageUsers.py add <username> [--role user|admin]   (asks for the password)
  ManageUsers.py passwd <username>                    (asks for the new password)
  ManageUsers.py role <username> user|admin
  ManageUsers.py remove <username>
  ManageUsers.py import-repo-users                    (copies users from the
        repository's users.json, hashing their passwords; then give them new
        passwords with passwd, since the old ones are in git history)

Roles: "user" may use NES and change only their own simulations; "admin" may
also change anyone's simulations and see /Diagnostic/Status.

For scripted use, --password-stdin reads the password from standard input
instead of asking.
"""

import argparse
import base64
import getpass
import hashlib
import json
import os
import re
import secrets
import sys
import tempfile

CONFIG_DIR = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "Source", "Core", "Config")
USERS_LOCAL = os.path.join(CONFIG_DIR, "users.local.json")
USERS_REPO = os.path.join(CONFIG_DIR, "users.json")
ITERATIONS = 600000  # PBKDF2-HMAC-SHA256, as recommended by OWASP (2023)
ROLES = ("user", "admin")
# NES uses the username as a folder name: keep it to these characters.
NAME_RE = re.compile(r"^[A-Za-z0-9_][A-Za-z0-9_.-]{0,63}$")


def hash_password(password):
    salt = secrets.token_bytes(16)
    digest = hashlib.pbkdf2_hmac("sha256", password.encode("utf-8"), salt, ITERATIONS)
    return "pbkdf2-sha256$%d$%s$%s" % (ITERATIONS, base64.b64encode(salt).decode(), base64.b64encode(digest).decode())


def load(path):
    if not os.path.exists(path):
        return {}
    with open(path) as f:
        return json.load(f)


def save(users):
    # Write to a temporary file and rename it, so the API never reads half a file.
    fd, tmp = tempfile.mkstemp(dir=CONFIG_DIR, prefix=".users.", suffix=".tmp")
    try:
        with os.fdopen(fd, "w") as f:
            json.dump(users, f, indent=2, sort_keys=True)
            f.write("\n")
        os.chmod(tmp, 0o600)
        os.replace(tmp, USERS_LOCAL)
    except BaseException:
        if os.path.exists(tmp):
            os.unlink(tmp)
        raise
    print("Saved %s" % os.path.normpath(USERS_LOCAL))


def ask_password(args, username):
    if args.password_stdin:
        password = sys.stdin.readline().rstrip("\n")
    else:
        password = getpass.getpass("Password for %s: " % username)
        if password != getpass.getpass("Repeat it: "):
            sys.exit("The passwords differ; nothing changed.")
    if len(password) < 8:
        sys.exit("Use a password of at least 8 characters; nothing changed.")
    return password


def need_user(users, name):
    if name not in users:
        sys.exit("No user %r in %s" % (name, os.path.normpath(USERS_LOCAL)))


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--password-stdin", action="store_true", help="read the password from standard input")
    sub = ap.add_subparsers(dest="cmd", required=True)
    sub.add_parser("list")
    p = sub.add_parser("add")
    p.add_argument("username")
    p.add_argument("--role", choices=ROLES, default="user")
    p = sub.add_parser("passwd")
    p.add_argument("username")
    p = sub.add_parser("role")
    p.add_argument("username")
    p.add_argument("role", choices=ROLES)
    p = sub.add_parser("remove")
    p.add_argument("username")
    sub.add_parser("import-repo-users")
    args = ap.parse_args()

    users = load(USERS_LOCAL)

    if args.cmd == "list":
        if not users:
            print("No users yet in %s" % os.path.normpath(USERS_LOCAL))
        for name in sorted(users):
            entry = users[name]
            kind = "hashed" if "password_hash" in entry else ("PLAIN TEXT" if "password" in entry else "none")
            print("%-24s role %-6s password %s" % (name, entry.get("role", "user"), kind))
        return

    if args.cmd == "add":
        if not NAME_RE.match(args.username):
            sys.exit("Usernames may use letters, digits, '_', '.' and '-' (not first), at most 64 characters.")
        if args.username in users:
            sys.exit("User %r already exists; use passwd or role to change it." % args.username)
        users[args.username] = {"password_hash": hash_password(ask_password(args, args.username)), "role": args.role}
        save(users)
    elif args.cmd == "passwd":
        need_user(users, args.username)
        users[args.username]["password_hash"] = hash_password(ask_password(args, args.username))
        users[args.username].pop("password", None)
        save(users)
    elif args.cmd == "role":
        need_user(users, args.username)
        users[args.username]["role"] = args.role
        save(users)
    elif args.cmd == "remove":
        need_user(users, args.username)
        del users[args.username]
        save(users)
    elif args.cmd == "import-repo-users":
        repo = load(USERS_REPO)
        added = []
        for name, entry in repo.items():
            if name in users or not isinstance(entry, dict):
                continue
            new = {"role": entry.get("role", "user")}
            if "password_hash" in entry:
                new["password_hash"] = entry["password_hash"]
            elif "password" in entry:
                new["password_hash"] = hash_password(entry["password"])
            else:
                continue
            users[name] = new
            added.append(name)
        save(users)
        print("Imported: %s" % (", ".join(added) if added else "nobody new"))
        if added:
            print("Their passwords are in the repository's git history: set new ones with 'passwd'.")


if __name__ == "__main__":
    main()
