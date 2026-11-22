#pragma once
#include <string>
#include <vector>

namespace subimport {

struct Channel {
    std::string channelId;
    std::string name;
};

// Parse a subscription export (Takeout CSV, NewPipe/Piped/FreeTube JSON, OPML,
// or any text containing UC... ids) into a de-duplicated list.
std::vector<Channel> parse(const std::string& text);

} // namespace subimport