#include "scriptlets.h"

#include <cstdint>
#include <unordered_set>

namespace scriptlets {

namespace {

bool isSpace(char c)
{
    return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f' || c == '\v';
}

// Is the character at 'at' escaped (after an odd number of backslashes)?
bool escaped(std::string_view text, size_t at)
{
    size_t n = 0;
    while (at > n && text[at - n - 1] == '\\')
        ++n;
    return n % 2 == 1;
}

// The first 'c' from 'from' on that isn't escaped, or npos.
size_t unescapedFind(std::string_view text, char c, size_t from)
{
    for (size_t at = text.find(c, from); at != std::string_view::npos; at = text.find(c, at + 1)) {
        if (!escaped(text, at))
            return at;
    }
    return std::string_view::npos;
}

// "\c" back to "c" (one backslash less), other escapes as they are.
std::string unescape(std::string_view text, char c)
{
    std::string out;
    out.reserve(text.size());
    for (size_t i = 0; i < text.size(); ++i) {
        if (text[i] == '\\' && i + 1 < text.size() && text[i + 1] == c && escaped(text, i + 1))
            continue;
        out += text[i];
    }
    return out;
}

// A JavaScript string literal.
void appendString(std::string &out, std::string_view s)
{
    static const char hex[] = "0123456789abcdef";
    out += '"';
    for (size_t i = 0; i < s.size(); ++i) {
        const unsigned char c = static_cast<unsigned char>(s[i]);
        if (c == '"' || c == '\\') {
            out += '\\';
            out += char(c);
        } else if (c < 0x20) {
            out += "\\u00";
            out += hex[c >> 4];
            out += hex[c & 15];
        } else if (c == 0xe2 && i + 2 < s.size() && static_cast<unsigned char>(s[i + 1]) == 0x80
                   && (static_cast<unsigned char>(s[i + 2]) == 0xa8 || static_cast<unsigned char>(s[i + 2]) == 0xa9)) {
            out += static_cast<unsigned char>(s[i + 2]) == 0xa8 ? "\\u2028" : "\\u2029"; // line ends for JS
            i += 2;
        } else {
            out += char(c);
        }
    }
    out += '"';
}

// ---- Bytes: numbers as 4 bytes (little-endian), strings as their size and bytes ----

void putNumber(std::string &out, uint32_t n)
{
    for (int i = 0; i < 4; ++i)
        out += char((n >> (8 * i)) & 0xff);
}

void putString(std::string &out, std::string_view s)
{
    putNumber(out, uint32_t(s.size()));
    out.append(s);
}

void putStrings(std::string &out, const std::vector<std::string> &list)
{
    putNumber(out, uint32_t(list.size()));
    for (const std::string &s : list)
        putString(out, s);
}

class Reader
{
public:
    explicit Reader(std::string_view data)
        : m_data(data)
    {
    }
    bool failed() const { return m_failed; }

    uint32_t number()
    {
        if (m_data.size() - m_at < 4) {
            m_failed = true;
            return 0;
        }
        uint32_t n = 0;
        for (int i = 0; i < 4; ++i)
            n |= uint32_t(static_cast<unsigned char>(m_data[m_at + i])) << (8 * i);
        m_at += 4;
        return n;
    }
    std::string string()
    {
        const uint32_t size = number();
        if (m_failed || m_data.size() - m_at < size) {
            m_failed = true;
            return {};
        }
        std::string s(m_data.substr(m_at, size));
        m_at += size;
        return s;
    }
    std::vector<std::string> strings()
    {
        std::vector<std::string> list;
        const uint32_t count = number();
        for (uint32_t i = 0; i < count && !m_failed; ++i)
            list.push_back(string());
        return list;
    }

private:
    std::string_view m_data;
    size_t m_at = 0;
    bool m_failed = false;
};

constexpr uint32_t kMagic = 0x31534443; // "CDS1"

// Names and aliases of a library, to their place in it.
std::unordered_map<std::string, size_t> nameIndex(const std::vector<Scriptlet> &library)
{
    std::unordered_map<std::string, size_t> index;
    for (size_t i = 0; i < library.size(); ++i) {
        index.emplace(library[i].name, i);
        for (const std::string &alias : library[i].aliases)
            index.emplace(alias, i);
    }
    return index;
}

// The scriptlet a rule calls ("json-prune" or "json-prune.js"), or npos. Shared functions
// (".fn") can't be called by a rule.
size_t resolve(const std::unordered_map<std::string, size_t> &index, const std::vector<Scriptlet> &library,
               const std::string &name)
{
    auto it = index.find(name);
    if (it == index.end())
        it = index.find(name + ".js");
    if (it == index.end())
        return std::string::npos;
    const std::string &found = library[it->second].name;
    if (found.size() >= 3 && found.compare(found.size() - 3, 3, ".fn") == 0)
        return std::string::npos;
    return it->second;
}

// "function name(…" (a scriptlet's body): its name, or empty.
std::string functionName(std::string_view body)
{
    constexpr std::string_view keyword = "function";
    size_t at = 0;
    while (at < body.size() && isSpace(body[at]))
        ++at;
    if (body.substr(at, keyword.size()) != keyword)
        return {};
    at += keyword.size();
    while (at < body.size() && isSpace(body[at]))
        ++at;
    const size_t start = at;
    while (at < body.size()
           && ((body[at] >= 'a' && body[at] <= 'z') || (body[at] >= 'A' && body[at] <= 'Z')
               || (body[at] >= '0' && body[at] <= '9') || body[at] == '_' || body[at] == '$'))
        ++at;
    return std::string(body.substr(start, at - start));
}

// Does the site 'domain' ("a.com", "name.*") cover this host?
bool covers(const std::string &host, const std::string &domain)
{
    if (domain.size() > 2 && domain.compare(domain.size() - 2, 2, ".*") == 0) {
        // name.* : name followed by any public suffix ("com", "co.uk"), or below it.
        const std::string name = domain.substr(0, domain.size() - 1); // "name."
        for (size_t at = 0; at != std::string::npos;) {
            if (host.compare(at, name.size(), name) == 0) {
                const std::string_view rest = std::string_view(host).substr(at + name.size());
                size_t dots = 0;
                for (char c : rest)
                    dots += c == '.';
                if (!rest.empty() && dots <= 1)
                    return true;
            }
            const size_t dot = host.find('.', at);
            at = dot == std::string::npos ? dot : dot + 1;
        }
        return false;
    }
    return host == domain
        || (host.size() > domain.size() && host.compare(host.size() - domain.size(), domain.size(), domain) == 0
            && host[host.size() - domain.size() - 1] == '.');
}

} // namespace

std::vector<std::string> parseCall(std::string_view text)
{
    std::vector<std::string> out;
    size_t at = 0;
    while (true) {
        while (at < text.size() && isSpace(text[at]))
            ++at;
        if (at >= text.size())
            break;
        const char quote = text[at];
        if (quote == '"' || quote == '\'' || quote == '`') {
            const size_t end = unescapedFind(text, quote, at + 1);
            if (end != std::string_view::npos) {
                size_t next = end + 1;
                while (next < text.size() && isSpace(text[next]))
                    ++next;
                if (next >= text.size() || text[next] == ',') {
                    out.push_back(unescape(text.substr(at + 1, end - at - 1), quote));
                    at = next + 1;
                    if (next >= text.size())
                        break;
                    continue;
                }
            }
        }
        size_t end = unescapedFind(text, ',', at);
        const bool last = end == std::string_view::npos;
        if (last)
            end = text.size();
        size_t argEnd = end;
        while (argEnd > at && isSpace(text[argEnd - 1]))
            --argEnd;
        out.push_back(unescape(text.substr(at, argEnd - at), ','));
        if (last)
            break;
        at = end + 1;
    }
    return out;
}

std::string pack(const std::vector<Scriptlet> &library, const std::vector<Rule> &rules)
{
    const auto index = nameIndex(library);
    // Only the scriptlets some rule calls, and what those need.
    std::vector<bool> used(library.size(), false);
    std::vector<size_t> pending;
    std::vector<const Rule *> kept;
    for (const Rule &rule : rules) {
        if (rule.call.empty()) {
            if (rule.exception)
                kept.push_back(&rule);
            continue;
        }
        const size_t i = resolve(index, library, rule.call.front());
        if (i == std::string::npos)
            continue;
        if (!rule.exception && library[i].requiresTrust && !rule.trusted)
            continue;
        kept.push_back(&rule);
        pending.push_back(i);
    }
    while (!pending.empty()) {
        const size_t i = pending.back();
        pending.pop_back();
        if (used[i])
            continue;
        used[i] = true;
        for (const std::string &dependency : library[i].dependencies) {
            const auto it = index.find(dependency);
            if (it != index.end())
                pending.push_back(it->second);
        }
    }

    std::string out;
    putNumber(out, kMagic);
    uint32_t count = 0;
    for (bool u : used)
        count += u;
    putNumber(out, count);
    for (size_t i = 0; i < library.size(); ++i) {
        if (!used[i])
            continue;
        const Scriptlet &s = library[i];
        putString(out, s.name);
        putStrings(out, s.aliases);
        putString(out, s.body);
        putStrings(out, s.dependencies);
        putNumber(out, s.requiresTrust);
    }
    putNumber(out, uint32_t(kept.size()));
    for (const Rule *rule : kept) {
        putStrings(out, rule->call);
        putStrings(out, rule->includes);
        putStrings(out, rule->excludes);
        putNumber(out, uint32_t(rule->trusted) | uint32_t(rule->exception) << 1);
    }
    return out;
}

std::shared_ptr<const Pack> Pack::read(std::string_view data)
{
    Reader in(data);
    if (data.empty() || in.number() != kMagic)
        return nullptr;
    auto pack = std::make_shared<Pack>();
    const uint32_t scriptlets = in.number();
    for (uint32_t i = 0; i < scriptlets && !in.failed(); ++i) {
        Scriptlet s;
        s.name = in.string();
        s.aliases = in.strings();
        s.body = in.string();
        s.dependencies = in.strings();
        s.requiresTrust = in.number() != 0;
        pack->m_library.push_back(std::move(s));
    }
    const uint32_t rules = in.number();
    for (uint32_t i = 0; i < rules && !in.failed(); ++i) {
        Rule r;
        r.call = in.strings();
        r.includes = in.strings();
        r.excludes = in.strings();
        const uint32_t flags = in.number();
        r.trusted = flags & 1;
        r.exception = flags & 2;
        pack->m_rules.push_back(std::move(r));
    }
    if (in.failed())
        return nullptr;
    pack->m_byName = nameIndex(pack->m_library);
    for (size_t i = 0; i < pack->m_rules.size(); ++i) {
        const Rule &r = pack->m_rules[i];
        if (r.includes.empty())
            pack->m_generic.push_back(i);
        for (const std::string &d : r.includes) {
            if (d.size() > 2 && d.compare(d.size() - 2, 2, ".*") == 0)
                pack->m_byEntity[d.substr(0, d.size() - 2)].push_back(i);
            else
                pack->m_byDomain[d].push_back(i);
        }
    }
    return pack;
}

std::string Pack::code(const std::string &host) const
{
    if (host.empty())
        return {};
    // The rules for this host: for it, for the domains it is under, for every site.
    std::vector<size_t> found = m_generic;
    auto add = [&](const std::unordered_map<std::string, std::vector<size_t>> &index, const std::string &key) {
        const auto it = index.find(key);
        if (it != index.end())
            found.insert(found.end(), it->second.begin(), it->second.end());
    };
    for (size_t at = 0; at != std::string::npos;) {
        const std::string level = host.substr(at); // "www.youtube.com", "youtube.com", "com"
        add(m_byDomain, level);
        // name.*: the level without its last one or two labels ("youtube" of "youtube.co.uk").
        const size_t last = level.rfind('.');
        if (last != std::string::npos && last > 0) {
            add(m_byEntity, level.substr(0, last));
            const size_t second = level.rfind('.', last - 1);
            if (second != std::string::npos && second > 0)
                add(m_byEntity, level.substr(0, second));
        }
        const size_t dot = host.find('.', at);
        at = dot == std::string::npos ? dot : dot + 1;
    }

    // Which apply (none of their exclusions covers the host), and which of them are
    // exceptions.
    std::unordered_set<size_t> seen;
    std::vector<std::pair<size_t, const Rule *>> calls; // (scriptlet, rule)
    std::unordered_set<std::string> cancelled;
    auto key = [](size_t scriptlet, const Rule &rule) {
        std::string k = std::to_string(scriptlet);
        for (size_t i = 1; i < rule.call.size(); ++i)
            k.append(1, '\0').append(rule.call[i]);
        return k;
    };
    for (size_t i : found) {
        if (!seen.insert(i).second)
            continue;
        const Rule &rule = m_rules[i];
        bool excluded = false;
        for (const std::string &d : rule.excludes)
            excluded = excluded || covers(host, d);
        if (excluded)
            continue;
        if (rule.exception && rule.call.empty())
            return {}; // "#@#+js()": no scriptlets on this site
        const size_t s = rule.call.empty() ? std::string::npos : resolve(m_byName, m_library, rule.call.front());
        if (s == std::string::npos)
            continue;
        if (rule.exception)
            cancelled.insert(key(s, rule));
        else if (!m_library[s].requiresTrust || rule.trusted)
            calls.emplace_back(s, &rule);
    }
    if (calls.empty())
        return {};

    // As uBO does: each function (scriptlets and what they need) once, in one scope where
    // they find each other by name, then the calls, each once, in the lists' order.
    std::string code = "(function(){\"use strict\";const scriptletGlobals={};\n";
    std::vector<bool> defined(m_library.size(), false);
    std::vector<size_t> pending;
    std::unordered_set<std::string> made;
    std::string run;
    for (const auto &[s, rule] : calls) {
        const std::string k = key(s, *rule);
        if (cancelled.count(k) || !made.insert(k).second)
            continue;
        const std::string name = functionName(m_library[s].body);
        if (name.empty())
            continue;
        pending.push_back(s);
        run += "try{" + name + "(";
        for (size_t i = 1; i < rule->call.size(); ++i) {
            if (i > 1)
                run += ',';
            appendString(run, rule->call[i]);
        }
        run += ")}catch(e){}\n";
    }
    if (run.empty())
        return {};
    while (!pending.empty()) {
        const size_t i = pending.back();
        pending.pop_back();
        if (defined[i])
            continue;
        defined[i] = true;
        for (const std::string &dependency : m_library[i].dependencies) {
            const auto it = m_byName.find(dependency);
            if (it != m_byName.end())
                pending.push_back(it->second);
        }
    }
    for (size_t i = 0; i < m_library.size(); ++i) {
        if (defined[i])
            code += m_library[i].body + "\n";
    }
    code += run;
    code += "})();";
    return code;
}

} // namespace scriptlets
