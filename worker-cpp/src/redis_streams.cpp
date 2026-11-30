#include "redis_streams.h"

#include <cstdlib>
#include <cstring>
#include <stdexcept>
#include <string>

#include <hiredis/hiredis.h>

namespace tiktokcliper {
namespace {

struct RedisUrl {
    std::string host = "127.0.0.1";
    int port = 6379;
    std::string password;
    int db = 0;
};

RedisUrl parse_redis_url(std::string url) {
    RedisUrl out;
    const std::string prefix = "redis://";
    if (url.rfind(prefix, 0) == 0) url = url.substr(prefix.size());
    else if (url.rfind("rediss://", 0) == 0) throw std::runtime_error("rediss TLS redis not supported by this minimal client; use redis:// on internal network");

    const auto at = url.rfind('@');
    if (at != std::string::npos) {
        std::string auth = url.substr(0, at);
        url = url.substr(at + 1);
        const auto colon = auth.find(':');
        out.password = colon == std::string::npos ? auth : auth.substr(colon + 1);
        if (!out.password.empty() && out.password.front() == ':') out.password.erase(0, 1);
    }

    const auto slash = url.find('/');
    std::string hostport = slash == std::string::npos ? url : url.substr(0, slash);
    if (slash != std::string::npos) {
        const std::string db = url.substr(slash + 1);
        if (!db.empty()) out.db = std::atoi(db.c_str());
    }
    const auto colon = hostport.rfind(':');
    if (colon != std::string::npos) {
        out.host = hostport.substr(0, colon);
        out.port = std::atoi(hostport.substr(colon + 1).c_str());
        if (out.port <= 0) out.port = 6379;
    } else if (!hostport.empty()) {
        out.host = hostport;
    }
    return out;
}

void check_reply(redisReply* reply, const std::string& what) {
    if (!reply) throw std::runtime_error(what + ": null redis reply");
    if (reply->type == REDIS_REPLY_ERROR) {
        std::string err = reply->str ? reply->str : "redis error";
        freeReplyObject(reply);
        throw std::runtime_error(what + ": " + err);
    }
}

} // namespace

RedisStreamsClient::RedisStreamsClient(const std::string& url) {
    const auto parsed = parse_redis_url(url);
    ctx_ = redisConnect(parsed.host.c_str(), parsed.port);
    if (!ctx_ || ctx_->err) {
        const std::string err = ctx_ ? ctx_->errstr : "redisConnect failed";
        if (ctx_) redisFree(ctx_);
        ctx_ = nullptr;
        throw std::runtime_error("redis connect failed: " + err);
    }
    if (!parsed.password.empty()) {
        redisReply* auth = static_cast<redisReply*>(redisCommand(ctx_, "AUTH %s", parsed.password.c_str()));
        check_reply(auth, "AUTH");
        if (auth) freeReplyObject(auth);
    }
    if (parsed.db != 0) {
        redisReply* select = static_cast<redisReply*>(redisCommand(ctx_, "SELECT %d", parsed.db));
        check_reply(select, "SELECT");
        if (select) freeReplyObject(select);
    }
}

RedisStreamsClient::~RedisStreamsClient() {
    if (ctx_) redisFree(ctx_);
}

void RedisStreamsClient::ensure_group(const std::string& queue, const std::string& group) {
    redisReply* reply = static_cast<redisReply*>(redisCommand(ctx_, "XGROUP CREATE %s %s 0 MKSTREAM", queue.c_str(), group.c_str()));
    if (reply && reply->type == REDIS_REPLY_ERROR) {
        const std::string err = reply->str ? reply->str : "";
        // BUSYGROUP means group already exists.
        if (err.find("BUSYGROUP") == std::string::npos) {
            freeReplyObject(reply);
            throw std::runtime_error("XGROUP CREATE failed: " + err);
        }
    }
    if (reply) freeReplyObject(reply);
}

redisReply* RedisStreamsClient::xreadgroup(const std::string& queue, const std::string& group, const std::string& consumer) {
    redisReply* reply = static_cast<redisReply*>(redisCommand(
        ctx_, "XREADGROUP GROUP %s %s COUNT 1 BLOCK 1000 STREAMS %s >",
        group.c_str(), consumer.c_str(), queue.c_str()));
    if (!reply) throw std::runtime_error("XREADGROUP: null redis reply");
    if (reply->type == REDIS_REPLY_ERROR) {
        const std::string err = reply->str ? reply->str : "redis error";
        freeReplyObject(reply);
        throw std::runtime_error("XREADGROUP failed: " + err);
    }
    return reply;
}

bool RedisStreamsClient::xack(const std::string& queue, const std::string& group, const std::string& id) {
    redisReply* reply = static_cast<redisReply*>(redisCommand(ctx_, "XACK %s %s %s", queue.c_str(), group.c_str(), id.c_str()));
    check_reply(reply, "XACK");
    const bool ok = reply && reply->type == REDIS_REPLY_INTEGER && reply->integer == 1;
    if (reply) freeReplyObject(reply);
    return ok;
}

bool RedisStreamsClient::xadd(const std::string& stream, const std::string& payload) {
    redisReply* reply = static_cast<redisReply*>(redisCommand(ctx_, "XADD %s * payload %b", stream.c_str(), payload.data(), payload.size()));
    check_reply(reply, "XADD");
    const bool ok = reply && (reply->type == REDIS_REPLY_STRING || reply->type == REDIS_REPLY_STATUS);
    if (reply) freeReplyObject(reply);
    return ok;
}

void RedisStreamsClient::free_reply(redisReply* reply) {
    if (reply) freeReplyObject(reply);
}

} // namespace tiktokcliper
