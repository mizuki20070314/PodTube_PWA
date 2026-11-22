#include "core/subimport.h"

#include <ArduinoJson.h>
#include <algorithm>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace subimport {

namespace {
namespace AJ = ArduinoJson;

std::string trim(const std::string& s) {
    size_t a = s.find_first_not_of(" \t\r\n");
    if (a == std::string::npos) return "";
    size_t b = s.find_last_not_of(" \t\r\n");
    return s.substr(a, b - a + 1);
}

std::string findUc(const std::string& s) {
    if (s.empty()) return "";
    size_t i = 0;
    while (true) {
        size_t pos = s.find("UC", i);
        if (pos == std::string::npos) return "";
        // collect run of allowed chars
        size_t j = pos + 2;
        while (j < s.size()) {
            char c = s[j];
            if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
                (c >= '0' && c <= '9') || c == '_' || c == '-') ++j;
            else break;
        }
        size_t len = j - pos;
        if (len >= 24) return s.substr(pos, 24);
        i = pos + 1;
    }
}

std::string asString(AJ::JsonVariant v) {
    if (v.is<const char*>()) return std::string(v.as<const char*>());
    if (v.is<std::string>()) return v.as<std::string>();
    return std::string();
}

void addChannel(std::map<std::string, std::string>& found,
                std::vector<std::string>& order,
                const std::string& id, const std::string& name) {
    if (found.find(id) == found.end()) {
        found[id] = name;
        order.push_back(id);
    } else if (found[id].empty() && !name.empty()) {
        found[id] = name;
    }
}

void walkJson(AJ::JsonVariant node,
              std::map<std::string, std::string>& found,
              std::vector<std::string>& order) {
    if (node.isNull()) return;
    if (node.is<AJ::JsonObject>()) {
        // candidates
        std::vector<AJ::JsonVariant> cands;
        cands.push_back(node["channelId"]);
        cands.push_back(node["id"]);
        cands.push_back(node["url"]);
        AJ::JsonVariant sn = node["snippet"];
        if (!sn.isNull()) {
            AJ::JsonVariant rid = sn["resourceId"];
            if (!rid.isNull()) cands.push_back(rid["channelId"]);
        }
        cands.push_back(node["xmlUrl"]);

        std::string id;
        for (auto& c : cands) {
            id = findUc(asString(c));
            if (!id.empty()) break;
        }
        if (!id.empty()) {
            std::string name;
            for (const char* nk : { "name", "title" }) {
                std::string v = asString(node[nk]);
                if (!v.empty()) { name = v; break; }
            }
            if (name.empty() && !sn.isNull()) {
                std::string v = asString(sn["title"]);
                if (!v.empty()) name = v;
            }
            addChannel(found, order, id, name);
        }

        std::vector<std::string> keys;
        for (AJ::JsonPair kv : node.as<AJ::JsonObject>()) keys.push_back(std::string(kv.key().c_str()));
        std::sort(keys.begin(), keys.end());
        for (auto& k : keys) {
            walkJson(node[k.c_str()], found, order);
        }
    } else if (node.is<AJ::JsonArray>()) {
        for (AJ::JsonVariant v : node.as<AJ::JsonArray>()) {
            walkJson(v, found, order);
        }
    }
}

std::vector<std::string> splitLines(const std::string& text) {
    std::vector<std::string> out;
    std::string cur;
    for (char c : text) {
        if (c == '\n') { out.push_back(cur); cur.clear(); }
        else if (c == '\r') { /* skip */ }
        else cur.push_back(c);
    }
    if (!cur.empty()) out.push_back(cur);
    return out;
}

// CSV line split with quote handling
std::vector<std::string> splitCsv(const std::string& line) {
    std::vector<std::string> cols;
    std::string cur;
    bool q = false;
    for (char ch : line) {
        if (ch == '"') q = !q;
        else if (ch == ',' && !q) { cols.push_back(cur); cur.clear(); }
        else cur.push_back(ch);
    }
    cols.push_back(cur);
    return cols;
}

std::string unescapeXml(const std::string& s) {
    std::string out = s;
    // simple replacements
    size_t pos = 0;
    auto repl = [&out](const std::string& from, const std::string& to) {
        size_t p = 0;
        while ((p = out.find(from, p)) != std::string::npos) {
            out.replace(p, from.size(), to);
            p += to.size();
        }
    };
    repl("&amp;", "&");
    repl("&quot;", "\"");
    return out;
}

} // namespace

std::vector<Channel> parse(const std::string& text) {
    std::map<std::string, std::string> found;
    std::vector<std::string> order;

    std::string trimmed = trim(text);

    // JSON
    if (!trimmed.empty() && (trimmed[0] == '{' || trimmed[0] == '[')) {
        AJ::JsonDocument doc;
        AJ::DeserializationError err = AJ::deserializeJson(doc, trimmed);
        if (!err) {
            walkJson(doc.as<AJ::JsonVariant>(), found, order);
        }
    }

    // CSV-ish
    if (order.empty() && trimmed.find(',') != std::string::npos) {
        for (auto& line : splitLines(trimmed)) {
            std::string id = findUc(line);
            if (id.empty()) continue;
            auto cols = splitCsv(line);
            std::string name = (cols.size() >= 3) ? trim(cols[2]) : std::string();
            // Lua: name = cols[3] (no trim) but fine? keep raw-ish trimmed? Lua uses cols[3] as-is. We'll not trim to be faithful? Use raw.
            if (cols.size() >= 3) name = cols[2];
            addChannel(found, order, id, name);
        }
    }

    // OPML
    if (order.empty() && trimmed.find("<outline") != std::string::npos) {
        size_t pos = 0;
        while (true) {
            size_t start = text.find("<outline", pos);
            if (start == std::string::npos) break;
            size_t end = text.find('>', start);
            if (end == std::string::npos) break;
            std::string tag = text.substr(start, end - start + 1);
            std::string id = findUc(tag);
            if (!id.empty()) {
                std::string nm;
                // text="..." or title="..."
                size_t tpos = tag.find("text=\"");
                if (tpos == std::string::npos) tpos = tag.find("title=\"");
                if (tpos != std::string::npos) {
                    size_t q1 = tag.find('"', tpos);
                    size_t q2 = tag.find('"', q1 + 1);
                    if (q1 != std::string::npos && q2 != std::string::npos) {
                        nm = tag.substr(q1 + 1, q2 - q1 - 1);
                        nm = unescapeXml(nm);
                    }
                }
                addChannel(found, order, id, nm);
            }
            pos = end + 1;
        }
    }

    // Fallback scan
    if (order.empty()) {
        size_t i = 0;
        while (true) {
            size_t pos = text.find("UC", i);
            if (pos == std::string::npos) break;
            size_t j = pos + 2;
            while (j < text.size()) {
                char c = text[j];
                if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
                    (c >= '0' && c <= '9') || c == '_' || c == '-') ++j;
                else break;
            }
            if (j - pos >= 24) {
                addChannel(found, order, text.substr(pos, 24), "");
                i = pos + 24;
            } else {
                i = pos + 1;
            }
        }
    }

    std::vector<Channel> out;
    for (auto& id : order) {
        Channel ch;
        ch.channelId = id;
        ch.name = found[id];
        out.push_back(ch);
    }
    return out;
}

} // namespace subimport