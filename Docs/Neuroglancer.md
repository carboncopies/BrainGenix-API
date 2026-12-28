# Neuroglancer on the API server

The API serves its own copy of [Neuroglancer](https://github.com/google/neuroglancer)
at `/Neuroglancer/`, next to the data it shows (`/Dataset/...`). Page and data
then have the same address, so browsers don't block one from loading the other,
and anyone who can reach the API can open a dataset, also through an SSH tunnel.
Pinning a version also means that stored datasets keep opening the same way.

A link has the form

```
http://<api address>/Neuroglancer/#!<Neuroglancer state, URL-encoded JSON>
```

Neither `/Neuroglancer/` nor `/Dataset/` asks for a sign-in.

## Installing it

Neuroglancer is a folder of static files. The API looks for it in
`/opt/BrainGenix/neuroglancer`, or in the folder given in `API.cfg`:

```ini
[Network.Neuroglancer]
Path=/opt/BrainGenix/neuroglancer
```

Download the build that we keep in this project's package registry, check it, and
install it, with a link that names the version in use:

```bash
URL=https://gitlab.braingenix.org/api/v4/projects/carboncopies%2FBrainGenix-API/packages/generic/neuroglancer/2.41.2
curl -fO "$URL/neuroglancer-2.41.2.tar.gz" && curl -fO "$URL/SHA256SUMS"
sha256sum -c --ignore-missing SHA256SUMS

sudo mkdir -p /opt/BrainGenix
sudo tar -xzf neuroglancer-2.41.2.tar.gz -C /opt/BrainGenix
sudo ln -sfn /opt/BrainGenix/neuroglancer-2.41.2 /opt/BrainGenix/neuroglancer
```

The download needs no sign-in.

The API looks at the folder at each request, so it needs no restart. To go to
another version, install it beside the old one and change the link.

### Building another version

Build the standard client (not the one in the `neuroglancer` Python package,
which needs its Python server). This needs Node 22 or later:

```bash
git clone --depth 1 --branch v2.41.2 https://github.com/google/neuroglancer.git
cd neuroglancer
npm ci
npm run build -- --no-typecheck --no-lint
```

The result is in `dist/client`. Copy its files, with `LICENSE`, to a new
`/opt/BrainGenix/neuroglancer-<version>` and change the link. The package
registry also has the source of 2.41.2 (`neuroglancer-2.41.2-source.tar.gz`), in
case it is no longer on GitHub.

## When it isn't installed

`/Neuroglancer/` then shows a page (status 503) that says so, with a link that
opens the same data in Google's copy, `http://neuroglancer-demo.appspot.com`.
That copy may need help from the user: browsers often switch it to `https`, and
an `https` page can't load data from an `http` address. The page explains what
to do.
