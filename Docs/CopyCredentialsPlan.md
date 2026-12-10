# Plan: copying BrainGenix accounts to another VM

Status: planned, not built (December 10, 2026).

A new `ManageUsers.py import-users` command would let an admin copy the BrainGenix accounts of one machine into
another machine's shared user store, so that everyone has the same username, password and role on both without
setting anything up again.

## Why

Each machine with a shared user store (`/etc/BrainGenix/API/`, see `Docs/API.md`, section "Users, roles and
passwords") has its own accounts. People who use more than one VM, or a laptop that talks to either, are asked to
choose the same password on each, so that the login saved by `PythonClient/setup-credentials.sh` works for all of
them. On a new VM that means every person runs `sudo braingenix-set-password` there again, and an admin re-creates
the admin roles.

Logging in to the API doesn't need an OS account of the same name: the API only checks `users.json`. So copying that
file's entries gives people working accounts on the new VM at once.

## The command

On the new (target) machine, with the old (source) machine's `users.json` on standard input:

```bash
ssh -p 2200 pve.braingenix.org cat /etc/BrainGenix/API/users.json \
    | sudo Tools/ManageUsers.py import-users -
```

The admin running this must be able to read the source file: it belongs to root, readable by the group `users`.

Options:

- `import-users <file>` or `-` for standard input.
- `--dry-run`: print what would change, change nothing.
- `--update`: also overwrite users that already exist on the target (their password hash and role). Without it,
  existing users are kept as they are and reported as skipped.
- `--only name1,name2`: import just these users.
- `--no-roles`: import everyone with role `user`; admins are then made on purpose with `role <name> admin`.

## What it does

1. Reads the source file and checks every entry the way the tool checks its own: a valid username (`NAME_RE`), a
   role of `user` or `admin`, and a `password_hash` in the tool's format. An entry with a plain-text `password`
   (the old repository format) is refused, never imported: its owner sets a new password instead.
2. Merges into the target's `users.json`: adds users the target lacks; with `--update`, replaces existing ones; else
   skips them.
3. Writes the file the same way as other commands (temporary file, then rename; owner root, group of the folder,
   mode 640), so a running API never reads half a file. The API reads the file at each login, so no restart is
   needed.
4. Prints one line per user: added, updated, skipped (exists), or refused (and why), and says which imported users
   have role `admin`, so that nobody becomes an admin unnoticed.

## What it doesn't copy

- **The token signing key** (`jwt_secret`). Each machine keeps its own, so a login token from one machine never works
  on another.
- **OS accounts.** It doesn't create VM accounts. People without one on the target can use the API there (scripts,
  BrainGenix-Manager's API features) but can't log in to the VM or run `sudo braingenix-set-password` there; an admin
  resets their password with `passwd` if needed.
- **Anything later.** It is a one-time copy: a password changed afterwards on one machine stays different on the
  other until someone runs the import again with `--update`. Keeping machines in sync automatically is a larger
  design (one central user store, or a sync job) and not part of this plan.

## Where it fits

- `init-shared` on a new machine, then `import-users` from an existing one, then `install-command` (which
  `init-shared` already runs). The setup steps in `Docs/API.md` would gain that one line.
- It changes nothing in the copy installed for `braingenix-set-password`, so `INSTALL_VERSION` stays as it is.

## Testing

As for `install-command`: in a user namespace (`unshare -r`) with the store's paths pointed at a scratch folder.
Cases: add to an empty store; existing users skipped, and replaced with `--update`; plain-text and invalid entries
refused; `--dry-run` changes nothing; `--no-roles`; file owner, group and mode afterwards. Then once for real, between
the two VMs.

## Effort

About an hour: the command, the checks and messages, the tests above, and the lines in `Docs/API.md`.
