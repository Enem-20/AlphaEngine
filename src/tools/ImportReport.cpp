#include "import/ImportCache.hpp"
#include <Alpha/Contracts/IO.hpp>

namespace imports {
namespace {
std::string escaped(Text value) {
    std::string result;
    for (char c : value) {
        if (c == '&') result += "&amp;";
        else if (c == '<') result += "&lt;";
        else if (c == '>') result += "&gt;";
        else if (c == '"') result += "&quot;";
        else result += c;
    }
    return result;
}

const Json::Object* entries(const Json::Value& item, Text name) {
    auto* value = item.find(name);
    return value ? value->getIf<Json::Object>() : nullptr;
}

// Render filenames as text only. The report can be opened offline, including
// on a workstation without the SDK or the original project.
Status report(const Path& folder) {
    auto index = readIndex(folder);
    if (index.empty()) return fail("Missing, empty or invalid import index");
    Alpha::IO::Writer rows;
    std::map<std::string, std::uintmax_t> sizes;
    std::uintmax_t total{};
    for (const auto& [source, item] : index) {
        const auto* inputs = entries(item, "inputs");
        const auto* products = entries(item, "files");
        if (!inputs || !inputs->contains(source) || !products) return fail("Invalid record for " + source);
        rows << "<article><section>";
        for (const auto& [key, stamp] : *inputs) {
            auto* value = stamp.getIf<std::string>();
            if (!value) return fail("Invalid dependency for " + source);
            rows << "<div>" << escaped(key) << (*value == "missing" ? " (absent)" : "") << "</div>";
        }
        rows << "</section><strong>" << escaped(source) << "</strong><section>";
        for (const auto& [key, stamp] : *products) {
            auto* expected = stamp.getIf<std::string>();
            if (!expected || !generated(key) || !local(folder, path(key)))
                return fail("Invalid output for " + source);
            const auto file = folder / path(key);
            auto [it, added] = sizes.try_emplace(key);
            std::error_code ec;
            if (added) {
                it->second = fs::file_size(file, ec);
                if (ec || digest(file) != *expected) return fail("Reimport missing or changed output " + key);
                total += it->second;
            }
            rows << "<div>" << escaped(key) << " <small>" << it->second << " B</small></div>";
        }
        if (products->empty()) rows << "<small>No separate files</small>";
        rows << "</section></article>\n";
    }
    Alpha::IO::out() << R"html(<!doctype html><html lang="en"><meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>AlphaEngine | Import dependencies</title>
<style>
body{background:#111720;color:#dce5ef;font:16px system-ui;margin:3vw}
h1{font-size:1.6rem} h2{font-size:1rem} header{position:sticky;top:0;background:#111720;padding:1em 0}
input{width:min(100%,32em);font:inherit;background:#202a37;color:white;border:1px solid #637792;border-radius:6px;padding:.6em}
article,nav{display:grid;grid-template-columns:1fr 1fr 1.25fr;gap:2em;align-items:center}
article{border-top:1px solid #334154;padding:1em 0;overflow-wrap:anywhere;font:14px/1.8 monospace}
article[hidden]{display:none}strong{color:#77e7c3}small,output{color:#adbed5}
@media(max-width:700px){article{display:block}nav{display:none}strong{display:block;margin:.5em 0}}
</style><h1>Import dependencies</h1><p>)html"
              << index.size() << " imports · " << sizes.size() << " unique output files · " << total
              << R"html( bytes on disk</p>
<header><input type="search" aria-label="Filter paths" placeholder="Find a source, input or output"> <output></output>
<nav><h2>Inputs →</h2><h2>Import →</h2><h2>Generated files</h2></nav></header>
)html" << rows.str() << R"html(<script>
const filter=document.querySelector('input'), rows=Array.from(document.querySelectorAll('article'));
const paths=rows.map(row=>row.textContent.toLowerCase());
function update(){
  const term=filter.value.toLowerCase().trim();
  let shown=0;
  rows.forEach((row,i)=>{row.hidden=!paths[i].includes(term); if(!row.hidden)shown++});
  document.querySelector('output').textContent=shown+' of '+rows.length+' imports';
}
filter.addEventListener('input',update);update();
</script></html>
)html";
    if (!Alpha::IO::out()) return fail("Cannot write report");
    return {};
}
}
}

int importReport(const char* folder) {
    auto result = imports::report(folder);
    if (result) return 0;
    Alpha::IO::err() << "Import report: " << result.error() << '\n';
    return 1;
}
