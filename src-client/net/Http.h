#pragma once
#include <string>
namespace levi_tiktok::net {
struct HttpResult { int status = 0; std::string body; std::string error; bool ok() const { return error.empty() && status >= 200 && status < 300; } };
HttpResult httpGet(std::string const& url, std::string const& headers = {});
}
