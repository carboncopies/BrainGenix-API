//==============================================================//
// This file is part of the BrainGenix-API Unified API Endpoint //
//==============================================================//

/*
    Description: Finds the files of the Neuroglancer web page that the API serves
                 at /Neuroglancer/, and makes the page shown when it isn't installed.
    Additional Notes: See Docs/Neuroglancer.md.
    Date Created: 2026-12-28
*/

#pragma once

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <system_error>


namespace NeuroglancerSite {

/** A Neuroglancer build is one flat folder, so only plain file names are served: no folders, no hidden files. */
inline bool ValidFileName(const std::string& _Name) {
    if (_Name.empty() || _Name.size() > 200 || _Name[0] == '.') {
        return false;
    }
    return std::all_of(_Name.begin(), _Name.end(), [](char C) {
        return (C >= 'a' && C <= 'z') || (C >= 'A' && C <= 'Z') || (C >= '0' && C <= '9')
            || C == '.' || C == '_' || C == '-';
    });
}

inline std::string ContentType(const std::string& _Name) {
    const std::string Extension = std::filesystem::path(_Name).extension().string();
    if (Extension == ".html") { return "text/html; charset=utf-8"; }
    if (Extension == ".js")   { return "text/javascript; charset=utf-8"; }
    if (Extension == ".css")  { return "text/css; charset=utf-8"; }
    if (Extension == ".wasm") { return "application/wasm"; }
    if (Extension == ".json" || Extension == ".map") { return "application/json"; }
    if (Extension == ".txt" || _Name == "LICENSE") { return "text/plain; charset=utf-8"; }
    return "application/octet-stream";
}

/** Checked at every request, so that installing Neuroglancer needs no restart of the API. */
inline bool Installed(const std::string& _Folder) {
    std::error_code Error;
    return !_Folder.empty() && std::filesystem::is_regular_file(std::filesystem::path(_Folder) / "index.html", Error);
}

inline bool ReadFile(const std::string& _Folder, const std::string& _Name, std::string* _Content) {
    if (!ValidFileName(_Name)) {
        return false;
    }
    const std::filesystem::path Path = std::filesystem::path(_Folder) / _Name;
    std::error_code Error;
    if (!std::filesystem::is_regular_file(Path, Error)) {
        return false;
    }
    std::ifstream Stream(Path, std::ios::binary);
    if (!Stream) {
        return false;
    }
    _Content->assign(std::istreambuf_iterator<char>(Stream), std::istreambuf_iterator<char>());
    return true;
}

/**
 * The page shown when this server has no Neuroglancer of its own. Which data to
 * show is in the part of the address after '#', which browsers don't send to the
 * server, so the page's script adds it to the link to Google's copy.
 */
inline std::string NotInstalledPage() {
    return R"HTML(<!doctype html>
<html lang="en">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1">
<title>Neuroglancer is not installed on this server</title>
<style>
body { font: 16px/1.5 system-ui, sans-serif; max-width: 44rem; margin: 3rem auto; padding: 0 1rem; color: #222; background: #fff; }
h1 { font-size: 1.5rem; }
.warning { border-left: 4px solid #c77700; background: #fff6e5; padding: .5rem 1rem; }
.button { display: inline-block; padding: .5rem 1rem; border-radius: 4px; background: #1a5fb4; color: #fff; }
code { background: #eee; padding: 0 .25rem; }
</style>
</head>
<body>
<h1>Neuroglancer is not installed on this server</h1>
<p>This BrainGenix API server normally shows your data in its own copy of
Neuroglancer, but it has none installed. Please tell the person who runs the
server: <code>Docs/Neuroglancer.md</code> in BrainGenix-API explains how to
install it. After that, this same link works.</p>

<h2>Until then: Google's copy</h2>
<p><a class="button" id="google" href="http://neuroglancer-demo.appspot.com/" rel="noreferrer">Open in Google's Neuroglancer</a></p>
<p id="nodata" hidden>This address doesn't say which dataset to show, so Google's copy will open empty.</p>
<div class="warning">
<p><strong>This may not work right away.</strong> Browsers, Chrome in particular,
often switch Google's page from <code>http</code> to <code>https</code>, and then
don't let it load data from an <code>http</code> address. You then see an empty
viewer and "Network or CORS error". If that happens, try one of these:</p>
<ul>
<li>In the address bar, change <code>https://</code> at the start back to
<code>http://</code> and press Enter.</li>
<li>In Chrome, if it switches back again: click the icon to the left of the
address, choose <em>Site settings</em>, set <em>Insecure content</em> to
<em>Allow</em>, and reload the page.</li>
</ul>
</div>
<script>
(function () {
  var link = document.getElementById("google");
  function update() {
    var hasData = location.hash.length > 1;
    link.href = "http://neuroglancer-demo.appspot.com/" + (hasData ? location.hash : "");
    document.getElementById("nodata").hidden = hasData;
  }
  window.addEventListener("hashchange", update);
  update();
})();
</script>
</body>
</html>
)HTML";
}

} // namespace NeuroglancerSite
