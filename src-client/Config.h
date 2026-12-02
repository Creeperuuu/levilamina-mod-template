#pragma once
#include <string>

namespace levi_tiktok {
struct Config {
    int version = 1;
    std::string username;
    bool autoConnect = true;
};
}
