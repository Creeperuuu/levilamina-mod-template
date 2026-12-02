#pragma once
#include <atomic>
#include <functional>
#include <string>
#include <thread>

namespace levi_tiktok {
class TikTokClient {
public:
    using ChatCallback = std::function<void(std::string)>;
    explicit TikTokClient(ChatCallback callback);
    ~TikTokClient();
    void start(std::string username);
    void stop();
private:
    void run(std::string username);
    ChatCallback mCallback;
    std::atomic<bool> mRunning{false};
    std::thread mThread;
};
}
