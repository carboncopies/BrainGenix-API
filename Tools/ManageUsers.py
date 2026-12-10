#!/usr/bin/env python3
"""
Manage the users of a BrainGenix API installation.

Where users are kept:

  Shared folder /etc/BrainGenix/API/ (or $BRAINGENIX_API_AUTH_DIR): the
  normal setup on a machine where several people start the API. Every API
  started there, from any checkout by any OS account in the folder's group,
  uses its users.json and its token signing key. Make it once with

    sudo Tools/ManageUsers.py init-shared [--group users]

  which copies this checkout's users.local.json (if any) and makes a new key.
  Then change users with sudo; anyone in the group can run `list`.

  This checkout's Source/Core/Config/users.local.json: used when there is no
  shared folder (e.g. on a laptop). Run as the OS user that runs the API.

Passwords are stored as salted PBKDF2-SHA256 hashes. The API reads the users
file at each login, so changes take effect without restarting the API.

  ManageUsers.py list
  ManageUsers.py add <username> [--role user|admin]   (asks for the password)
  ManageUsers.py passwd <username>                    (asks for the new password)
  ManageUsers.py role <username> user|admin
  ManageUsers.py remove <username>
  ManageUsers.py import-repo-users                    (copies users from the
        repository's users.json, hashing their passwords; then give them new
        passwords with passwd, since the old ones are in git history)
  ManageUsers.py init-shared [--group users]          (as root, see above;
        also runs install-command)
  ManageUsers.py install-command [--remove]           (as root: lets everyone
        on this machine run 'sudo braingenix-set-password', see below)
  ManageUsers.py check [--setup]                      (anyone: prints what an
        admin still has to do on this machine; nothing when all is well.
        Build.sh, Run.sh, DevRun.sh and Setup.sh run it)
  sudo ManageUsers.py set-my-password                 (for everyone: sets the
        password of the BrainGenix user named like your OS account, making
        it with role "user" if it doesn't exist yet)

'sudo braingenix-set-password' does set-my-password from any folder, without
a BrainGenix-API checkout. install-command puts a root-owned copy of this
file in /usr/local/lib/braingenix/, the command in /usr/local/bin/, and a
sudo rule in /etc/sudoers.d/ that lets every account run that command (and
nothing else) as root, without asking for a password, since accounts that
log in with an SSH key may have none. The name still comes from sudo, so
each person can set only their own password. Run install-command again after
an update of this file, so the copy matches.

Roles: "user" may use NES and change only their own simulations; "admin" may
also change anyone's simulations and see /Diagnostic/Status.

For scripted use, --password-stdin reads the password from standard input
instead of asking. --dir names the folder to use instead of the default.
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

CONFIG_DIR = os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "Source", "Core", "Config"))
USERS_REPO = os.path.join(CONFIG_DIR, "users.json")
DEFAULT_SHARED_DIR = "/etc/BrainGenix/API"
INSTALLED_COPY = "/usr/local/lib/braingenix/ManageUsers.py"
SET_PASSWORD_COMMAND = "/usr/local/bin/braingenix-set-password"
SUDOERS_RULE = "/etc/sudoers.d/braingenix-set-password"
# Raise INSTALL_VERSION when a change to this file means the copy installed by
# install-command must be replaced (e.g. the users file format, or what
# set-my-password does). Then 'check' tells admins to run install-command again.
INSTALL_VERSION = 2   # 2: braingenix-set-password --password-stdin (for tools like BrainGenix-Manager)
ITERATIONS = 600000  # PBKDF2-HMAC-SHA256, as recommended by OWASP (2023)
ROLES = ("user", "admin")
# NES uses the username as a folder name: keep it to these characters.
NAME_RE = re.compile(r"^[A-Za-z0-9_][A-Za-z0-9_.-]{0,63}$")


def hash_password(password):
    salt = secrets.token_bytes(16)
    digest = hashlib.pbkdf2_hmac("sha256", password.encode("utf-8"), salt, ITERATIONS)
    return "pbkdf2-sha256$%d$%s$%s" % (ITERATIONS, base64.b64encode(salt).decode(), base64.b64encode(digest).decode())


class Store:
    """Where the users file and signing key are, as the API finds them."""

    def __init__(self, folder=None):
        env = os.environ.get("BRAINGENIX_API_AUTH_DIR", "")
        shared = folder or env or DEFAULT_SHARED_DIR
        if folder or env or os.path.isdir(shared):
            self.shared = True
            self.dir = os.path.normpath(shared)
            self.users = os.path.join(self.dir, "users.json")
            self.secret = os.path.join(self.dir, "jwt_secret")
        else:
            self.shared = False
            self.dir = CONFIG_DIR
            self.users = os.path.join(CONFIG_DIR, "users.local.json")
            self.secret = os.path.join(CONFIG_DIR, "jwt_secret.local")

    def load(self):
        return load(self.users)

    def save(self, users):
        write_file(self.users, (json.dumps(users, indent=2, sort_keys=True) + "\n").encode(), self)
        print("Saved %s" % self.users)


def load(path):
    if not os.path.exists(path):
        return {}
    try:
        with open(path) as f:
            return json.load(f)
    except PermissionError:
        sys.exit("Unable to read %s: run with sudo, or ask an admin to add your OS account to its group." % path)


def write_file(path, data, store):
    # Write to a temporary file and rename it, so the API never reads half a file.
    # Shared files are root's, readable by the folder's group; checkout files
    # are readable only by their owner.
    try:
        fd, tmp = tempfile.mkstemp(dir=os.path.dirname(path), prefix=".tmp.")
    except PermissionError:
        sys.exit("Unable to write in %s: run this with sudo." % os.path.dirname(path))
    try:
        with os.fdopen(fd, "wb") as f:
            f.write(data)
        if store.shared:
            os.chown(tmp, -1, os.stat(store.dir).st_gid)
            os.chmod(tmp, 0o640)
        else:
            os.chmod(tmp, 0o600)
        os.replace(tmp, path)
    except BaseException:
        if os.path.exists(tmp):
            os.unlink(tmp)
        raise


def init_shared(store, group):
    import grp
    if os.geteuid() != 0:
        sys.exit("init-shared makes %s owned by root: run it with sudo." % store.dir)
    try:
        gid = grp.getgrnam(group).gr_gid
    except KeyError:
        sys.exit("No group %r" % group)
    parent = os.path.dirname(store.dir)
    os.makedirs(parent, mode=0o755, exist_ok=True)
    os.makedirs(store.dir, mode=0o750, exist_ok=True)
    os.chown(store.dir, 0, gid)
    os.chmod(store.dir, 0o750)
    print("Folder %s: owner root, group %s, mode 750" % (store.dir, group))
    if os.path.exists(store.users):
        print("Keeping the users already in %s" % store.users)
        os.chown(store.users, 0, gid)
        os.chmod(store.users, 0o640)
    else:
        local = os.path.join(CONFIG_DIR, "users.local.json")
        users = load(local)
        store.save(users)
        print("Copied %d user(s) from %s" % (len(users), local) if users else
              "No users yet: add them with 'sudo %s add <name>'" % sys.argv[0])
    if os.path.exists(store.secret) and os.path.getsize(store.secret) >= 32:
        print("Keeping the signing key in %s" % store.secret)
        os.chown(store.secret, 0, gid)
        os.chmod(store.secret, 0o640)
    else:
        write_file(store.secret, secrets.token_bytes(32), store)
        print("Made a new signing key in %s" % store.secret)
    print("Restart running APIs so they use the shared folder. OS accounts not in group %r can't start the API." % group)
    install_command()


def install_root_file(path, data, mode):
    """Writes a file owned by root:root with this mode, replacing it in one step."""
    fd, tmp = tempfile.mkstemp(dir=os.path.dirname(path), prefix=".tmp.")
    try:
        with os.fdopen(fd, "wb") as f:
            f.write(data)
        os.chown(tmp, 0, 0)
        os.chmod(tmp, mode)
        os.replace(tmp, path)
    except BaseException:
        if os.path.exists(tmp):
            os.unlink(tmp)
        raise


def install_command(remove=False):
    """Lets every account here run 'sudo braingenix-set-password' (as root)."""
    import shutil
    import subprocess
    if os.geteuid() != 0:
        sys.exit("install-command writes to /usr/local and /etc/sudoers.d: run it with sudo.")
    if remove:
        for path in (SUDOERS_RULE, SET_PASSWORD_COMMAND, INSTALLED_COPY):
            if os.path.exists(path):
                os.unlink(path)
                print("Removed %s" % path)
        return
    if not os.path.isdir(DEFAULT_SHARED_DIR):
        sys.exit("No shared folder %s on this machine: run 'sudo %s init-shared' first." % (DEFAULT_SHARED_DIR, sys.argv[0]))
    visudo = shutil.which("visudo") or "/usr/sbin/visudo"
    if not os.path.exists(visudo):
        sys.exit("visudo not found: is sudo installed?")
    python = os.path.realpath(sys.executable)
    st = os.stat(python)
    if st.st_uid != 0 or st.st_mode & 0o022:
        sys.exit("%s must belong to root and be writable only by root: run this with the system python3." % python)

    # A root-owned copy: the sudo rule must not point into someone's checkout,
    # whose owner could change the file and so run anything as root.
    folder = os.path.dirname(INSTALLED_COPY)
    os.makedirs(folder, mode=0o755, exist_ok=True)
    os.chown(folder, 0, 0)
    os.chmod(folder, 0o755)
    with open(os.path.abspath(__file__), "rb") as f:
        install_root_file(INSTALLED_COPY, f.read(), 0o644)
    print("Copied this tool to %s" % INSTALLED_COPY)

    command = """#!/bin/sh
# Sets the password of your own BrainGenix user (named like your OS account)
# in %(shared)s:  sudo braingenix-set-password
# Installed by BrainGenix-API Tools/ManageUsers.py install-command.
# With --password-stdin it reads the new password, once, from standard input.
if [ "$(id -u)" != 0 ] || [ -z "$SUDO_USER" ] || [ "$SUDO_USER" = root ]; then
    echo "Run it as yourself with sudo: sudo braingenix-set-password" >&2
    exit 1
fi
case "$*" in
    "") Options="" ;;
    --password-stdin) Options="--password-stdin" ;;
    *) echo "Usage: sudo braingenix-set-password [--password-stdin]" >&2; exit 2 ;;
esac
exec /usr/bin/env -i SUDO_USER="$SUDO_USER" PATH=/usr/bin:/bin %(python)s -I %(copy)s $Options set-my-password
""" % {"shared": DEFAULT_SHARED_DIR, "python": python, "copy": INSTALLED_COPY}
    install_root_file(SET_PASSWORD_COMMAND, command.encode(), 0o755)
    print("Made the command %s" % SET_PASSWORD_COMMAND)

    rule = """# Installed by BrainGenix-API Tools/ManageUsers.py install-command.
# Every account may set the password of its own BrainGenix user, and run
# nothing else this way: with no arguments ("") or with --password-stdin only.
ALL ALL=(root) NOPASSWD: %s ""
ALL ALL=(root) NOPASSWD: %s --password-stdin
""" % (SET_PASSWORD_COMMAND, SET_PASSWORD_COMMAND)
    fd, tmp = tempfile.mkstemp(dir=os.path.dirname(SUDOERS_RULE), prefix=".tmp.")
    try:
        with os.fdopen(fd, "w") as f:
            f.write(rule)
        os.chmod(tmp, 0o440)
        check = subprocess.run([visudo, "-cf", tmp], capture_output=True, text=True)
        if check.returncode != 0:
            sys.exit("visudo refused the sudo rule, nothing installed there:\n%s%s" % (check.stdout, check.stderr))
        os.replace(tmp, SUDOERS_RULE)
    finally:
        if os.path.exists(tmp):
            os.unlink(tmp)
    print("Added the sudo rule %s" % SUDOERS_RULE)
    print("Everyone on this machine can now run: sudo braingenix-set-password")


def installed_version():
    """INSTALL_VERSION of the installed copy: None if not installed, 0 if it has none."""
    if not (os.path.exists(SET_PASSWORD_COMMAND) and os.path.exists(INSTALLED_COPY)):
        return None
    try:
        with open(INSTALLED_COPY) as f:
            found = re.search(r"^INSTALL_VERSION = (\d+)", f.read(), re.M)
    except OSError:
        return None
    return int(found.group(1)) if found else 0


def admin_reminders(setup=False):
    """What an admin still has to do on this machine, as lines to print; [] when nothing."""
    tool = "Tools/ManageUsers.py"
    if not os.path.isdir(DEFAULT_SHARED_DIR):
        if not setup:
            return []
        return ["No shared login store %s on this machine. That is fine on a personal machine." % DEFAULT_SHARED_DIR,
                "On a machine that several people use, an admin runs, once:  sudo %s init-shared" % tool,
                "(until then the API uses the users in this checkout, or the repository's users.json)."]
    version = installed_version()
    if version is None:
        return ["The command braingenix-set-password is not installed here, so people can't set their",
                "BrainGenix password with 'sudo braingenix-set-password'. An admin runs:  sudo %s install-command" % tool]
    if version < INSTALL_VERSION:
        return ["braingenix-set-password runs an older copy of ManageUsers.py (version %d; this checkout has %d)."
                % (version, INSTALL_VERSION),
                "An admin runs:  sudo %s install-command" % tool]
    return []


def print_admin_reminders(setup=False):
    lines = admin_reminders(setup)
    if lines:
        print("[BrainGenix-API] Admin to do on this machine:", file=sys.stderr)
        for line in lines:
            print("  " + line, file=sys.stderr)
    return lines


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


def need_user(users, name, store):
    if name not in users:
        sys.exit("No user %r in %s" % (name, store.users))


def main():
    # The options may come before or after the command name.
    common = argparse.ArgumentParser(add_help=False)
    common.add_argument("--password-stdin", action="store_true", default=argparse.SUPPRESS,
                        help="read the password from standard input")
    common.add_argument("--dir", default=argparse.SUPPRESS,
                        help="use this shared folder (default %s if it exists, else this checkout)" % DEFAULT_SHARED_DIR)
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter,
                                 parents=[common])
    sub = ap.add_subparsers(dest="cmd", required=True)
    _add_parser = sub.add_parser
    sub.add_parser = lambda name: _add_parser(name, parents=[common])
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
    sub.add_parser("set-my-password")
    p = sub.add_parser("check")
    p.add_argument("--setup", action="store_true", help="also mention a missing shared folder (for Setup.sh)")
    p = sub.add_parser("install-command")
    p.add_argument("--remove", action="store_true", help="remove the command, its copy of this tool and the sudo rule")
    p = sub.add_parser("init-shared")
    p.add_argument("--group", default="users", help="OS group whose members may start the API (default users)")
    args = ap.parse_args()
    args.password_stdin = getattr(args, "password_stdin", False)
    args.dir = getattr(args, "dir", None)

    if args.cmd == "init-shared":
        init_shared(Store(args.dir or DEFAULT_SHARED_DIR), args.group)
        return
    if args.cmd == "install-command":
        install_command(args.remove)
        return
    if args.cmd == "check":
        sys.exit(1 if print_admin_reminders(args.setup) else 0)

    installed = os.path.abspath(__file__) == INSTALLED_COPY
    if not installed and args.cmd != "set-my-password":
        print_admin_reminders()
    if installed and not os.path.isdir(DEFAULT_SHARED_DIR):
        sys.exit("No shared folder %s on this machine: ask an admin." % DEFAULT_SHARED_DIR)
    store = Store(DEFAULT_SHARED_DIR if installed else args.dir)
    users = store.load()

    if args.cmd == "set-my-password":
        # The name comes from sudo, not from the command line, so each person
        # can set only their own password.
        me = os.environ.get("SUDO_USER", "")
        if os.geteuid() != 0 or not me or me == "root":
            sys.exit("Run this as yourself with sudo: sudo %s set-my-password" % sys.argv[0])
        if not NAME_RE.match(me):
            sys.exit("Your OS account name %r can't be a BrainGenix username; ask an admin." % me)
        entry = users.get(me)
        print(("Setting the BrainGenix password of %r (role %s) in %s" % (me, entry.get("role", "user"), store.users))
              if entry else ("Making BrainGenix user %r (role user) in %s" % (me, store.users)))
        entry = entry or {"role": "user"}
        entry["password_hash"] = hash_password(ask_password(args, me))
        entry.pop("password", None)
        users[me] = entry
        store.save(users)
        print("Next, save it where your scripts will find it: in your BrainEmulationChallenge folder, run\n"
              "    PythonClient/setup-credentials.sh\n"
              "(see the PythonClient's Docs/LoggingIn.md).")
        return

    if args.cmd == "list":
        if not users:
            print("No users yet in %s" % store.users)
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
        store.save(users)
    elif args.cmd == "passwd":
        need_user(users, args.username, store)
        users[args.username]["password_hash"] = hash_password(ask_password(args, args.username))
        users[args.username].pop("password", None)
        store.save(users)
    elif args.cmd == "role":
        need_user(users, args.username, store)
        users[args.username]["role"] = args.role
        store.save(users)
    elif args.cmd == "remove":
        need_user(users, args.username, store)
        del users[args.username]
        store.save(users)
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
        store.save(users)
        print("Imported: %s" % (", ".join(added) if added else "nobody new"))
        if added:
            print("Their passwords are in the repository's git history: set new ones with 'passwd'.")


if __name__ == "__main__":
    main()
