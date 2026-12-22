// HTTP GET through libcurl (tag sources and cover downloads), with a small rate limiter per host.
#pragma once

#include <string>
#include <vector>

namespace at {

bool httpAvailable();  // false when built without libcurl
// headers: "Name: value" lines. minIntervalMs: wait so requests to the same host are spaced out.
bool httpGet(const std::string& url, std::string& out, std::string& err, const std::vector<std::string>& headers = {},
             int minIntervalMs = 0);
std::string urlEncode(const std::string& s);
std::string userAgent();

}  // namespace at
