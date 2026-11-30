#pragma once

#include <string>

struct redisContext;
struct redisReply;

namespace tiktokcliper {

// Minimal Redis Streams client. Worker remains no-DB; Redis is the only backend channel.
class RedisStreamsClient {
public:
    explicit RedisStreamsClient(const std::string& url);
    ~RedisStreamsClient();

    RedisStreamsClient(const RedisStreamsClient&) = delete;
    RedisStreamsClient& operator=(const RedisStreamsClient&) = delete;

    void ensure_group(const std::string& queue, const std::string& group);
    redisReply* xreadgroup(const std::string& queue, const std::string& group, const std::string& consumer);
    bool xack(const std::string& queue, const std::string& group, const std::string& id);
    bool xadd(const std::string& stream, const std::string& payload);
    void free_reply(redisReply* reply);

private:
    redisContext* ctx_ = nullptr;
};

} // namespace tiktokcliper
