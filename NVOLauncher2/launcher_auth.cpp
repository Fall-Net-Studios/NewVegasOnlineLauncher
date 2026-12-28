#include "launcher.h"

#include <nlohmann/json.hpp>

using json = nlohmann::json;

static std::string JsonString(const json& j, const char* key)
{
    auto it = j.find(key);
    return (it != j.end() && it->is_string()) ? it->get<std::string>() : std::string();
}

AuthStartResult StartAuth()
{
    AuthStartResult result;
    std::string response;
    if (!httpGet(BASE_URL + "/auth/start", response, 10)) {
        errortext("Failed to start auth session.");
        return result;
    }

    const json j = json::parse(response, nullptr, false);
    if (!j.is_object()) {
        errortext("Failed to parse /auth/start response.");
        return result;
    }
    result.sessionId = JsonString(j, "session_id");
    result.discordUrl = JsonString(j, "discord_auth_url");
    result.steamUrl = JsonString(j, "steam_auth_url");
    result.ok = !result.sessionId.empty() && !result.discordUrl.empty() && !result.steamUrl.empty();
    return result;
}

LoginStatusResult GetLoginStatus(const std::string& sessionId)
{
    LoginStatusResult result;
    std::string response;
    if (!httpGet(BASE_URL + "/login/status?session=" + UrlEncode(sessionId), response, 5))
        return result;

    const json j = json::parse(response, nullptr, false);
    if (!j.is_object()) {
        errortext("Failed to parse /login/status response.");
        return result;
    }
    result.discordId = JsonString(j, "discord_id");
    result.steamId = JsonString(j, "steam_id");
    result.accountId = JsonString(j, "account_id");
    result.hasAccount = j.contains("has_account") && j["has_account"].is_boolean() ? j["has_account"].get<bool>() : !result.accountId.empty();
    result.complete = j.contains("complete") && j["complete"].is_boolean() && j["complete"].get<bool>();
    result.valid = true;
    return result;
}

bool NotifyMultiplayerServer(const AuthenticatedSession& auth, const std::string& serverUrl)
{
    const json body = { {"session_id", auth.sessionId}, {"account_id", auth.accountId},
                        {"steam_id", auth.steamId}, {"discord_id", auth.discordId} };
    std::string response;
    const std::string url = serverUrl + "/join";
    if (!httpPostJson(url, body.dump(), response, 5)) {
        errortext("Failed to notify multiplayer server at " + url);
        return false;
    }
    return true;
}
