#pragma once

// uBlock Origin's scriptlets: the "##+js(name, args…)" rules of the filter lists. Each one
// runs a small script of uBO's in the pages of a site, before the site's own (YouTube's ads,
// for one, can only be taken out of the player's data this way). Brave does the same.
//  - The browser process (adblock.cpp) reads the rules and the library of scriptlets
//    (uBO's, as Ghostery publishes them) and packs them: pack().
//  - Renderers get the pack with each browser (webview.cpp: extra_info) and, when a
//    document's script context is created, run what applies to its host: Pack::code()
//    (renderer.cpp).
// No Qt here: renderers (cid.dll on Windows) have none.

#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace scriptlets {

// One of the library: a scriptlet ("json-prune.js") or a function they share ("safe-self.fn").
struct Scriptlet {
    std::string name;
    std::vector<std::string> aliases; // "json-prune", "rpnt"…
    std::string body;                 // "function jsonPrune(…){…}"
    std::vector<std::string> dependencies;
    bool requiresTrust = false; // "trusted-…": only for rules of trusted lists
};

// A "+js" rule.
struct Rule {
    std::vector<std::string> call;               // the scriptlet's name, then its arguments
    std::vector<std::string> includes, excludes; // sites ("a.com", "name.*"); no includes: all
    bool trusted = false;   // from uBO's own lists: may use trusted scriptlets
    bool exception = false; // "#@#+js(…)": cancels that call there (with no call, all of them)
};

// "name, arg, 'arg, with commas', …" (what is inside "+js(…)") as name then arguments, as
// uBO reads them: an argument in quotes is taken as it is, one without ends at the first
// comma that isn't "\,".
std::vector<std::string> parseCall(std::string_view text);

// Rules and the scriptlets they use (with what those use), as bytes for renderers.
std::string pack(const std::vector<Scriptlet> &library, const std::vector<Rule> &rules);

class Pack
{
public:
    // Null if 'data' isn't a pack (an empty one: the ad blocker is off).
    static std::shared_ptr<const Pack> read(std::string_view data);

    // The script for a document of this host (lowercase): its scriptlets, each run once,
    // with their arguments. Empty if none applies.
    std::string code(const std::string &host) const;

private:
    std::vector<Scriptlet> m_library;
    std::unordered_map<std::string, size_t> m_byName; // names and aliases
    std::vector<Rule> m_rules;
    std::unordered_map<std::string, std::vector<size_t>> m_byDomain; // rules by included site
    std::unordered_map<std::string, std::vector<size_t>> m_byEntity; // by "name" of "name.*"
    std::vector<size_t> m_generic; // rules for every site
};

} // namespace scriptlets
