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

Build the standard client (not the one in the `neuroglancer` Python package,
which needs its Python server). This needs Node 22 or later:

```bash
git clone --depth 1 --branch v2.41.2 https://github.com/google/neuroglancer.git
cd neuroglancer
npm ci
npm run build -- --no-typecheck --no-lint
```

Then install the result, with a link that names the version in use:

```bash
sudo mkdir -p /opt/BrainGenix/neuroglancer-2.41.2
sudo cp dist/client/* LICENSE /opt/BrainGenix/neuroglancer-2.41.2/
sudo ln -sfn /opt/BrainGenix/neuroglancer-2.41.2 /opt/BrainGenix/neuroglancer
```

The API looks at the folder at each request, so it needs no restart. To go to
another version, install it beside the old one and change the link.

## When it isn't installed

`/Neuroglancer/` then shows a page (status 503) that says so, with a link that
opens the same data in Google's copy, `http://neuroglancer-demo.appspot.com`.
That copy may need help from the user: browsers often switch it to `https`, and
an `https` page can't load data from an `http` address. The page explains what
to do.
