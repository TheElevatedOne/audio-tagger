// The file view filter (F3). Mp3tag syntax:
//   artist HAS beatles            title IS "Yesterday"         genre MISSING
//   comment PRESENT               %_bitrate% GREATER 192       year LESS 1990
//   title MATCHES "^the\s"        "$len(%title%)" GREATER 30   NOT album HAS live
//   (artist HAS a OR artist HAS b) AND year EQUAL 1999
// Text without an operator matches files where any field (or the file name) contains it.
#pragma once

#include <memory>
#include <string>

#include "track.hpp"

namespace at {

struct FilterNode;

class Filter {
public:
    Filter() = default;
    explicit Filter(const std::string& expr);
    bool valid() const { return error_.empty(); }
    const std::string& error() const { return error_; }
    bool empty() const { return !root_; }
    bool matches(const Track& t) const;

private:
    std::shared_ptr<FilterNode> root_;
    std::string error_;
};

}  // namespace at
