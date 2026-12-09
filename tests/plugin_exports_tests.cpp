#include "cod4x_abi.h"

#include "portal_cod4x/plugin_version.h"

#include <algorithm>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <string_view>
#include <vector>

namespace
{
struct ChatMessage
{
    int slot;
    std::string message;
};

struct RegisteredCommand
{
    std::string Name;
    xcommand_t Handler = nullptr;
    int DefaultPower = 0;
};

std::vector<std::string> g_logs;
std::vector<ChatMessage> g_chats;
std::vector<std::string> g_commands;
std::vector<std::string> g_dropped_players;
std::vector<RegisteredCommand> g_registered_commands;
std::vector<std::string> g_command_arguments;
std::string g_empty_command_argument;
std::string g_player_name = "TestPlayer";
std::uint64_t g_player_id = 76561198000000001ULL;
std::uint64_t g_player_steam_id = 76561198000000001ULL;
std::string g_active_bans_response;
std::string g_receipt_response;
int g_receipt_mode = 0;
bool g_receipt_header_sent = false;
int g_command_invoker_slot = 0;

void AssertTrue(bool condition, const char* failureMessage)
{
    if (!condition)
    {
        std::cerr << "Assertion failed: " << failureMessage << '\n';
        std::exit(1);
    }
}

std::string FormatMessage(const char* fmt, va_list args)
{
    char buffer[2048] = {};
    std::vsnprintf(buffer, sizeof(buffer), fmt, args);
    return std::string(buffer);
}
}

extern "C" void COD4X_CALL Plugin_Printf(const char* fmt, ...)
{
    va_list args;
    va_start(args, fmt);
    g_logs.emplace_back(FormatMessage(fmt, args));
    va_end(args);
}

extern "C" void COD4X_CALL Plugin_ChatPrintf(int slot, const char* fmt, ...)
{
    va_list args;
    va_start(args, fmt);
    g_chats.push_back({slot, FormatMessage(fmt, args)});
    va_end(args);
}

extern "C" void COD4X_CALL Plugin_Cbuf_AddText(const char* text)
{
    g_commands.emplace_back(text == nullptr ? "" : text);
}

extern "C" void COD4X_CALL Plugin_DropClient(unsigned int clientnum, const char* reason)
{
    g_dropped_players.emplace_back(std::to_string(clientnum) + ":" + (reason == nullptr ? "" : reason));
}

extern "C" void COD4X_CALL Plugin_AddCommand(const char* name, xcommand_t command, int defaultpower)
{
    g_registered_commands.push_back(RegisteredCommand{name == nullptr ? "" : name, command, defaultpower});
}

extern "C" int COD4X_CALL Plugin_Cmd_GetInvokerSlot()
{
    return g_command_invoker_slot;
}

extern "C" int COD4X_CALL Plugin_Cmd_Argc()
{
    return static_cast<int>(g_command_arguments.size());
}

extern "C" char* COD4X_CALL Plugin_Cmd_Argv(int arg)
{
    if (arg < 0 || static_cast<std::size_t>(arg) >= g_command_arguments.size())
    {
        return g_empty_command_argument.data();
    }

    return g_command_arguments[static_cast<std::size_t>(arg)].data();
}

extern "C" qboolean COD4X_CALL Plugin_CanPlayerUseCommand(int, const char*)
{
    return qtrue;
}

extern "C" ftRequest_t* COD4X_CALL Plugin_HTTP_MakeHttpRequest(
    const char* url,
    const char*,
    byte*,
    int,
    const char* headers)
{
    if (!g_receipt_response.empty() && url != nullptr &&
        std::string_view(url).find("/events/player-connected") != std::string_view::npos)
    {
        g_receipt_header_sent = headers != nullptr &&
            std::string_view(headers).find("X-Portal-Credential-Rotation-Id: ") != std::string_view::npos;
        const std::string_view nonceHeader = "X-Portal-Credential-Nonce: ";
        const auto headerText = std::string_view(headers ? headers : "");
        const auto nonceStart = headerText.find(nonceHeader);
        const auto receiptNonce = g_receipt_response.find("\"nonce\":\"");
        if (nonceStart != std::string_view::npos && receiptNonce != std::string::npos)
        {
            g_receipt_response.replace(receiptNonce + std::strlen("\"nonce\":\""), 36,
                headerText.substr(nonceStart + nonceHeader.size(), 36));
        }
        auto* request = new ftRequest_t{};
        request->stage = 100;
        request->code = 202;
        request->extrecvmsg = new msg_t{};
        request->extrecvmsg->data = reinterpret_cast<byte*>(g_receipt_response.data());
        request->extrecvmsg->cursize = static_cast<int>(g_receipt_response.size());
        if (g_receipt_mode == 2)
        {
            static char pendingPost[] = "POST /events HTTP/1.1\r\n";
            request->sendmsg.data = reinterpret_cast<byte*>(pendingPost);
            request->sendmsg.cursize = sizeof(pendingPost) - 1;
        }
        return request;
    }
    if (!g_receipt_response.empty() && url != nullptr &&
        std::string_view(url).find("/events/") != std::string_view::npos)
    {
        auto* request = new ftRequest_t{};
        request->code = 202;
        return request;
    }
    if (!g_active_bans_response.empty() && url != nullptr &&
        std::string_view(url).find("/active-bans?") != std::string_view::npos)
    {
        auto* request = new ftRequest_t{};
        request->code = 200;
        request->extrecvmsg = new msg_t{};
        request->extrecvmsg->data = reinterpret_cast<byte*>(g_active_bans_response.data());
        request->extrecvmsg->cursize = static_cast<int>(g_active_bans_response.size());
        return request;
    }
    return nullptr;
}

extern "C" int COD4X_CALL Plugin_HTTP_SendReceiveData(ftRequest_t* request)
{
    if (request && request->stage == 100 && g_receipt_mode != 0)
    {
        static char redirect[] = "GET /redirected HTTP/1.1\r\n";
        request->sendmsg.data = reinterpret_cast<byte*>(redirect);
        request->sendmsg.cursize = sizeof(redirect) - 1;
        request->stage = 101;
        return 0;
    }
    if (request && request->stage == 101)
    {
        request->sendmsg.data = nullptr;
        request->sendmsg.cursize = 0;
    }
    return request ? 1 : -1;
}

extern "C" void COD4X_CALL Plugin_HTTP_FreeObj(ftRequest_t* request)
{
    delete request->extrecvmsg;
    delete request;
}

extern "C" int COD4X_CALL Plugin_GetSlotCount()
{
    return 64;
}

extern "C" char* COD4X_CALL Plugin_GetPlayerName(int)
{
    return g_player_name.data();
}

extern "C" std::uint64_t COD4X_CALL Plugin_GetPlayerID(unsigned int)
{
    return g_player_id;
}

extern "C" std::uint64_t COD4X_CALL Plugin_GetPlayerSteamID(unsigned int)
{
    return g_player_steam_id;
}

extern "C" unsigned int COD4X_CALL Plugin_GetClientNumForClient(client_t*)
{
    return 0;
}

extern "C" clientScoreboard_t COD4X_CALL Plugin_GetClientScoreboard(int)
{
    return clientScoreboard_t{10, 0, 0, 0};
}

extern "C" const char* COD4X_CALL Plugin_NET_AdrToStringShortMT(netadr_t*, char* buf, int len)
{
    if (buf != nullptr && len > 0)
    {
        std::snprintf(buf, static_cast<std::size_t>(len), "%s", "127.0.0.1:28960");
        return buf;
    }

    return "127.0.0.1:28960";
}

extern "C" void COD4X_CALL Plugin_Cvar_VariableStringBuffer(const char* cvarname, char* buff, size_t size)
{
    if (buff == nullptr || size == 0)
    {
        return;
    }

    const char* value = "";
    if (cvarname != nullptr)
    {
        if (std::strcmp(cvarname, "mapname") == 0)
        {
            value = "mp_crash";
        }
        else if (std::strcmp(cvarname, "gamename") == 0)
        {
            value = "Call of Duty 4";
        }
        else if (std::strcmp(cvarname, "sv_hostname") == 0)
        {
            value = "XI Test Server";
        }
        else if (std::strcmp(cvarname, "fs_game") == 0)
        {
            value = "mods/xtreme";
        }
    }

    std::snprintf(buff, size, "%s", value);
}

extern "C"
{
int OnInit();
void OnTerminate();
void OnFrame();
void OnClientAuthorized();
void OnPlayerGotAuthInfo(netadr_t* from, std::uint64_t* playerid, std::uint64_t* steamid, char* rejectmsg, qboolean* returnNow, client_t* client);
void OnClientCommand(client_t* client, const char* command);
void OnMessageSent(char* message, int slot, qboolean* show, int mode);
void OnSpawnServer();
void OnExitLevel();
void OnPlayerConnect(int clientnum, netadr_t* netaddress, char* pbguid, char* userinfo, int authstatus, char* deniedmsg, int deniedmsgbufmaxlen);
void OnClientEnterWorld(client_t* client);
void OnPlayerDC(client_t* client, const char* reason);
void OnPlayerGetBanStatus(baninfo_t* baninfo, char* message, int len);
void OnPlayerAddBan(baninfo_t* baninfo);
void OnPlayerRemoveBan(baninfo_t* baninfo);
void OnInfoRequest(pluginInfo_t* info);
}

int main()
{
    g_logs.clear();
    g_chats.clear();
    g_commands.clear();
    g_dropped_players.clear();
    g_registered_commands.clear();

    pluginInfo_t info = {};
    OnInfoRequest(&info);

    AssertTrue(info.handlerVersion.major == PLUGIN_HANDLER_VERSION_MAJOR, "Handler major version should match ABI definition.");
    AssertTrue(info.handlerVersion.minor == PLUGIN_HANDLER_VERSION_MINOR, "Handler minor version should match ABI definition.");
    AssertTrue(info.pluginVersion.major == portal_cod4x::kPluginVersionMajor, "Plugin major version should match generated version metadata.");
    AssertTrue(info.pluginVersion.minor == portal_cod4x::kPluginVersionMinor, "Plugin minor version should match generated version metadata.");
    AssertTrue(std::string(info.fullName).find("portal-cod4x-plugin") != std::string::npos, "Plugin full name should be populated.");
    AssertTrue(
        std::string(info.shortDescription).find(std::string(portal_cod4x::kPluginSemanticVersion)) != std::string::npos,
        "Plugin short description should include the semantic version.");

    const int initResult = OnInit();
    AssertTrue(initResult == 0, "OnInit should return success code.");
    AssertTrue(!g_chats.empty(), "OnInit should send at least one chat message.");
    AssertTrue(g_chats.front().slot == -1, "Startup broadcast should target all players with slot -1.");
    AssertTrue(g_chats.front().message.front() == '\x15',
        "Native chat must disable localization so a language key cannot expand beyond the prepared byte budget.");
    AssertTrue(g_chats.front().message.find("version") != std::string::npos, "Startup broadcast should contain a version string.");
    AssertTrue(!g_logs.empty(), "OnInit should emit at least one log message.");

    const auto registeredHealthCommand = std::find_if(
        g_registered_commands.begin(),
        g_registered_commands.end(),
        [](const RegisteredCommand& command) { return command.Name == "portalpluginhealth"; });

    const auto registeredLogLevelCommand = std::find_if(
        g_registered_commands.begin(),
        g_registered_commands.end(),
        [](const RegisteredCommand& command) { return command.Name == "portalpluginloglevel"; });

    AssertTrue(registeredHealthCommand != g_registered_commands.end(), "Expected portalpluginhealth command to be registered.");
    AssertTrue(registeredHealthCommand->DefaultPower == 98, "portalpluginhealth default power should be 98.");
    AssertTrue(registeredHealthCommand->Handler != nullptr, "portalpluginhealth command handler should be registered.");
    AssertTrue(registeredLogLevelCommand != g_registered_commands.end(), "Expected portalpluginloglevel command to be registered.");
    AssertTrue(registeredLogLevelCommand->DefaultPower == 98, "portalpluginloglevel default power should be 98.");
    AssertTrue(registeredLogLevelCommand->Handler != nullptr, "portalpluginloglevel command handler should be registered.");

    const std::size_t commandsBeforeHealth = g_commands.size();
    const std::size_t chatsBeforeHealth = g_chats.size();
    g_command_invoker_slot = 0;
    registeredHealthCommand->Handler();

    bool foundConsay = false;
    for (std::size_t i = commandsBeforeHealth; i < g_commands.size(); ++i)
    {
        if (g_commands[i].rfind("consay ", 0) == 0)
        {
            foundConsay = true;
        }

    }

    AssertTrue(foundConsay, "portalpluginhealth should emit console output through consay when invoked by a player.");
    AssertTrue(g_chats.size() == chatsBeforeHealth + 1 && g_chats.back().slot == 0 &&
        g_chats.back().message.starts_with("\x15^5(PM)^7 ^4[^1XI-BOT^4]^7 "),
        "portalpluginhealth should notify the invoker through prefixed native private chat.");

    const std::size_t commandCountAfterPlayerInvoke = g_commands.size();
    const std::size_t logCountBeforeRconInvoke = g_logs.size();
    g_command_invoker_slot = -1;
    registeredHealthCommand->Handler();
    AssertTrue(
        g_commands.size() == commandCountAfterPlayerInvoke,
        "portalpluginhealth should not emit tell/consay server commands for RCON invocation.");

    bool foundRconHealthReportLog = false;
    for (std::size_t i = logCountBeforeRconInvoke; i < g_logs.size(); ++i)
    {
        if (g_logs[i].find("portalpluginhealth report") != std::string::npos)
        {
            foundRconHealthReportLog = true;
            break;
        }
    }

    AssertTrue(foundRconHealthReportLog, "RCON invocation should emit the same console health report lines.");

    bool foundHealthReportLog = false;
    for (const auto& logEntry : g_logs)
    {
        if (logEntry.find("portalpluginhealth report") != std::string::npos)
        {
            foundHealthReportLog = true;
            break;
        }
    }

    AssertTrue(foundHealthReportLog, "portalpluginhealth should emit health report lines to console output.");

    g_command_invoker_slot = -1;
    g_command_arguments = {"portalpluginloglevel"};
    const std::size_t logCountBeforeLevelQuery = g_logs.size();
    registeredLogLevelCommand->Handler();

    bool foundCurrentLevelLog = false;
    bool foundUsageLog = false;
    for (std::size_t i = logCountBeforeLevelQuery; i < g_logs.size(); ++i)
    {
        if (g_logs[i].find("plugin log level is info (2)") != std::string::npos)
        {
            foundCurrentLevelLog = true;
        }

        if (g_logs[i].find("usage: portalpluginloglevel <debug|info|error|1|2|3>") != std::string::npos)
        {
            foundUsageLog = true;
        }
    }

    AssertTrue(foundCurrentLevelLog, "portalpluginloglevel with no arguments should report current level.");
    AssertTrue(foundUsageLog, "portalpluginloglevel with no arguments should print usage guidance.");

    g_command_invoker_slot = 0;
    g_command_arguments = {"portalpluginloglevel", "debug"};
    const std::size_t logCountBeforeDebugSet = g_logs.size();
    const std::size_t chatCountBeforeDebugSet = g_chats.size();
    registeredLogLevelCommand->Handler();

    bool foundDebugSetLog = false;
    for (std::size_t i = logCountBeforeDebugSet; i < g_logs.size(); ++i)
    {
        if (g_logs[i].find("plugin log level set to debug (1)") != std::string::npos)
        {
            foundDebugSetLog = true;
            break;
        }
    }

    AssertTrue(foundDebugSetLog, "portalpluginloglevel debug should update log level.");

    bool foundDebugSetChat = false;
    for (std::size_t i = chatCountBeforeDebugSet; i < g_chats.size(); ++i)
    {
        if (g_chats[i].slot == 0 && g_chats[i].message.find("plugin log level set to debug (1)") != std::string::npos)
        {
            foundDebugSetChat = true;
            break;
        }
    }

    AssertTrue(foundDebugSetChat, "portalpluginloglevel should notify a player invoker when level changes.");

    g_command_invoker_slot = 0;
    g_command_arguments = {"portalpluginloglevel", "info", "extra"};
    const std::size_t logCountBeforeTooManyArgs = g_logs.size();
    registeredLogLevelCommand->Handler();

    bool foundTooManyArgsLog = false;
    for (std::size_t i = logCountBeforeTooManyArgs; i < g_logs.size(); ++i)
    {
        if (g_logs[i].find("too many arguments for portalpluginloglevel") != std::string::npos)
        {
            foundTooManyArgsLog = true;
            break;
        }
    }

    AssertTrue(foundTooManyArgsLog, "portalpluginloglevel should reject extra arguments.");

    g_command_invoker_slot = 0;
    g_command_arguments = {"portalpluginloglevel", "banana"};
    const std::size_t logCountBeforeInvalidLevel = g_logs.size();
    registeredLogLevelCommand->Handler();

    bool foundInvalidLevelLog = false;
    for (std::size_t i = logCountBeforeInvalidLevel; i < g_logs.size(); ++i)
    {
        if (g_logs[i].find("invalid portalpluginloglevel value: banana") != std::string::npos)
        {
            foundInvalidLevelLog = true;
            break;
        }
    }

    AssertTrue(foundInvalidLevelLog, "portalpluginloglevel should reject unknown level values.");

    g_command_invoker_slot = -1;
    g_command_arguments = {"portalpluginloglevel", "3"};
    const std::size_t logCountBeforeNumericLevel = g_logs.size();
    registeredLogLevelCommand->Handler();

    bool foundNumericSetLog = false;
    for (std::size_t i = logCountBeforeNumericLevel; i < g_logs.size(); ++i)
    {
        if (g_logs[i].find("plugin log level set to error (3)") != std::string::npos)
        {
            foundNumericSetLog = true;
            break;
        }
    }

    AssertTrue(foundNumericSetLog, "portalpluginloglevel numeric input should map to known levels.");

    for (const auto& arguments : std::vector<std::vector<std::string>>{
        {"portalpluginloglevel"}, {"portalpluginloglevel", "debug"},
        {"portalpluginloglevel", "info", "extra"}, {"portalpluginloglevel", "banana"}})
    {
        g_command_invoker_slot = 0;
        g_command_arguments = arguments;
        const auto before = g_chats.size();
        registeredLogLevelCommand->Handler();
        AssertTrue(g_chats.size() > before, "Every player log-level response must produce chat.");
        for (auto i = before; i < g_chats.size(); ++i)
        {
            AssertTrue(g_chats[i].slot == 0 &&
                g_chats[i].message.starts_with("\x15^5(PM)^7 ^4[^1XI-BOT^4]^7 ") &&
                g_chats[i].message.size() <= 150,
                "Every log-level response must carry the private header and literal framing within the byte limit.");
        }
    }

    const std::size_t logCountAfterInit = g_logs.size();
    const std::size_t chatCountBeforeNoopCallbacks = g_chats.size();
    client_t fakeClient{};

    OnFrame();
    OnClientAuthorized();
    OnClientCommand(&fakeClient, "!commands");

    qboolean show = qtrue;
    char chatMessage[] = "Hello world";
    netadr_t playerAddress{};
    playerAddress.type = NA_IP;
    playerAddress.address.ip[0] = 127;
    playerAddress.address.ip[1] = 0;
    playerAddress.address.ip[2] = 0;
    playerAddress.address.ip[3] = 1;

    OnMessageSent(chatMessage, 0, &show, 0);
    OnSpawnServer();
    OnExitLevel();
    OnPlayerConnect(0, &playerAddress, nullptr, nullptr, 0, nullptr, 0);
    OnClientEnterWorld(&fakeClient);
    OnPlayerDC(&fakeClient, "quit");

    AssertTrue(g_logs.size() >= logCountAfterInit, "OnFrame and OnClientAuthorized should be safe to invoke.");
    AssertTrue(
        g_chats.size() == chatCountBeforeNoopCallbacks,
        "Plugin should not emit private chat responses for portal-owned commands like !commands.");

    baninfo_t banInfo{};
    banInfo.playerid = g_player_id;
    std::snprintf(banInfo.message, sizeof(banInfo.message), "%s", "Portal callback ban reason");

    OnPlayerAddBan(&banInfo);

    char authenticatedRejectMessage[1024] = {};
    std::uint64_t authenticatedPlayerId = g_player_id;
    std::uint64_t authenticatedSteamId = g_player_id;
    qboolean returnNow = qfalse;
    OnPlayerGotAuthInfo(
        &playerAddress,
        &authenticatedPlayerId,
        &authenticatedSteamId,
        authenticatedRejectMessage,
        &returnNow,
        &fakeClient);
    AssertTrue(
        std::strlen(authenticatedRejectMessage) > 0,
        "OnPlayerGotAuthInfo should reject a player already present in the ban cache.");
    AssertTrue(returnNow == qfalse, "OnPlayerGotAuthInfo should let CoD4x perform the rejection drop.");

    char banMessage[256] = {};
    OnPlayerGetBanStatus(&banInfo, banMessage, static_cast<int>(sizeof(banMessage)));
    AssertTrue(std::strlen(banMessage) > 0, "OnPlayerGetBanStatus should return a ban message for cached ban entries.");

    char existingBanMessage[256] = "Existing ban explanation";
    std::snprintf(banInfo.message, sizeof(banInfo.message), "%s", "Earlier ban-info explanation");
    OnPlayerGetBanStatus(&banInfo, existingBanMessage, static_cast<int>(sizeof(existingBanMessage)));
    AssertTrue(
        std::string(existingBanMessage) == "Existing ban explanation" &&
            std::string(banInfo.message) == "Earlier ban-info explanation",
        "OnPlayerGetBanStatus should preserve an earlier hook's response.");

    const RegisteredCommand* registeredDumpBanListCommand = nullptr;
    for (const auto& command : g_registered_commands)
    {
        if (command.Name == "dumpbanlist")
        {
            registeredDumpBanListCommand = &command;
            break;
        }
    }

    AssertTrue(registeredDumpBanListCommand != nullptr, "dumpbanlist command should be registered.");

    const std::size_t logCountBeforeDump = g_logs.size();
    registeredDumpBanListCommand->Handler();

    bool foundDumpEntry = false;
    bool foundDumpCount = false;
    for (std::size_t i = logCountBeforeDump; i < g_logs.size(); ++i)
    {
        if (g_logs[i].find("playerid: ") != std::string::npos &&
            g_logs[i].find("reason: Portal callback ban reason") != std::string::npos)
        {
            foundDumpEntry = true;
        }

        if (g_logs[i].find("1 Active bans") != std::string::npos)
        {
            foundDumpCount = true;
        }
    }

    AssertTrue(foundDumpEntry, "dumpbanlist should emit the server-origin ban entry in simplebanlist format.");
    AssertTrue(foundDumpCount, "dumpbanlist should emit the active ban count line.");

    const RegisteredCommand* registeredDumpPortalBanListCommand = nullptr;
    for (const auto& command : g_registered_commands)
    {
        if (command.Name == "dumpportalbanlist")
        {
            registeredDumpPortalBanListCommand = &command;
            break;
        }
    }

    AssertTrue(registeredDumpPortalBanListCommand != nullptr, "dumpportalbanlist command should be registered.");
    AssertTrue(
        registeredDumpPortalBanListCommand->DefaultPower == 30,
        "dumpportalbanlist command should use the ban-list default power.");

    const std::size_t logCountBeforePortalDump = g_logs.size();
    registeredDumpPortalBanListCommand->Handler();

    bool foundPortalDumpCount = false;
    for (std::size_t i = logCountBeforePortalDump; i < g_logs.size(); ++i)
    {
        if (g_logs[i].find("0 Active portal bans") != std::string::npos)
        {
            foundPortalDumpCount = true;
            break;
        }
    }

    AssertTrue(foundPortalDumpCount, "dumpportalbanlist should emit the portal ban count line.");

    OnPlayerRemoveBan(&banInfo);

    char clearedBanMessage[256] = {};
    OnPlayerGetBanStatus(&banInfo, clearedBanMessage, static_cast<int>(sizeof(clearedBanMessage)));
    AssertTrue(
        std::strlen(clearedBanMessage) == 0,
        "OnPlayerGetBanStatus should not return a ban message after OnPlayerRemoveBan clears the cache.");

    OnTerminate();
    const std::filesystem::path configPath = "portal-cod4x-plugin.config.json";
    AssertTrue(!std::filesystem::exists(configPath), "Export test must not overwrite an existing runtime config.");
    {
        std::ofstream config(configPath);
        config << "{\"ingestBaseUrl\":\"https://example.test/ingest\","
            "\"ingestSubscriptionKey\":\"sub-key-test\","
            "\"gameServerId\":\"11111111-2222-3333-4444-555555555555\"}";
    }
    g_active_bans_response = "{\"data\":{\"items\":[{\"type\":\"Ban\","
        "\"player\":{\"guid\":\"101\",\"steamId\":\"76561198000000002\"}}]}}";
    g_player_id = 999;
    g_player_steam_id = 0;
    AssertTrue(OnInit() == 0, "Configured export runtime must initialize.");
    OnFrame();
    OnFrame();
    authenticatedPlayerId = 999;
    authenticatedSteamId = 76561198000000002ULL;
    authenticatedRejectMessage[0] = '\0';
    OnPlayerGotAuthInfo(&playerAddress, &authenticatedPlayerId, &authenticatedSteamId,
        authenticatedRejectMessage, &returnNow, &fakeClient);
    AssertTrue(authenticatedRejectMessage[0] == '\0',
        "Auth hook must never reject solely on the unverified steamidPending pointer.");
    g_player_id = 0;
    authenticatedPlayerId = 101;
    OnPlayerGotAuthInfo(&playerAddress, &authenticatedPlayerId, &authenticatedSteamId,
        authenticatedRejectMessage, &returnNow, &fakeClient);
    AssertTrue(authenticatedRejectMessage[0] == '\0',
        "Pending Steam ID substituted into callback playerId must not match a Portal GUID when both engine IDs are zero.");
    g_player_id = 101;
    authenticatedPlayerId = 999;
    OnPlayerGotAuthInfo(&playerAddress, &authenticatedPlayerId, nullptr,
        authenticatedRejectMessage, &returnNow, &fakeClient);
    AssertTrue(authenticatedRejectMessage[0] != '\0',
        "Auth hook must preserve genuine engine player-ID matching instead of trusting the callback's substituted ID.");
    g_player_id = 999;
    authenticatedRejectMessage[0] = '\0';
    g_player_steam_id = authenticatedSteamId;
    OnPlayerGotAuthInfo(&playerAddress, &authenticatedPlayerId, nullptr,
        authenticatedRejectMessage, &returnNow, &fakeClient);
    AssertTrue(authenticatedRejectMessage[0] != '\0' && returnNow == qfalse,
        "Auth hook must reject on verified engine Steam ID even with a different player ID.");
    char existingRejection[1024] = "Prior rejection";
    OnPlayerGotAuthInfo(&playerAddress, &authenticatedPlayerId, &authenticatedSteamId,
        existingRejection, &returnNow, &fakeClient);
    AssertTrue(std::string(existingRejection) == "Prior rejection", "Auth hook must preserve another hook's rejection.");
    banInfo.playerid = 999;
    banInfo.steamid = authenticatedSteamId;
    char shortBanMessage[8] = {};
    OnPlayerGetBanStatus(&banInfo, shortBanMessage, sizeof(shortBanMessage));
    constexpr char expectedBanMessage[] = "You are banned from this server.";
    AssertTrue(std::string(shortBanMessage) == "You are" &&
        std::string_view(banInfo.message, sizeof(expectedBanMessage)) ==
            std::string_view(expectedBanMessage, sizeof(expectedBanMessage)),
        "Ban-status hook must forward verified Steam ID and respect the output buffer bound.");
    banInfo.steamid = 0;
    clearedBanMessage[0] = '\0';
    OnPlayerGetBanStatus(&banInfo, clearedBanMessage, sizeof(clearedBanMessage));
    AssertTrue(clearedBanMessage[0] == '\0', "Zero Steam ID must not match a different player-ID ban.");
    authenticatedRejectMessage[0] = '\0';
    OnPlayerGotAuthInfo(&playerAddress, nullptr, nullptr, authenticatedRejectMessage, &returnNow, &fakeClient);
    AssertTrue(authenticatedRejectMessage[0] != '\0', "Verified Steam identity alone must support auth rejection.");
    authenticatedRejectMessage[0] = '\0';
    OnPlayerGotAuthInfo(&playerAddress, &authenticatedPlayerId, &authenticatedSteamId,
        authenticatedRejectMessage, &returnNow, nullptr);
    AssertTrue(authenticatedRejectMessage[0] == '\0', "Null client must not promote pending Steam identity.");
    OnTerminate();
    g_active_bans_response.clear();
    g_receipt_response = "{\"credentialReceipt\":{\"protocolVersion\":2,"
        "\"gameServerId\":\"11111111-2222-3333-4444-555555555555\","
        "\"subscriptionId\":\"cod4x-server-11111111-2222-3333-4444-555555555555\","
        "\"rotationId\":\"aaaaaaaa-bbbb-cccc-dddd-eeeeeeeeeeee\","
        "\"nonce\":\"00000000-0000-0000-0000-000000000000\",\"receiptMac\":\"" +
        std::string(64, 'a') + "\"}}";
    for (int mode = 0; mode < 3; ++mode)
    {
        {
            std::ofstream config(configPath);
            config << "{\"ingestBaseUrl\":\"https://example.test/ingest\","
                "\"ingestSubscriptionKey\":\"sub-key-test\","
                "\"gameServerId\":\"11111111-2222-3333-4444-555555555555\","
                "\"gameType\":\"CallOfDuty4x\","
                "\"credentialRotationId\":\"aaaaaaaa-bbbb-cccc-dddd-eeeeeeeeeeee\"}";
        }
        g_receipt_mode = mode;
        g_receipt_header_sent = false;
        g_player_id = 2000 + mode;
        g_player_steam_id = 0;
        AssertTrue(OnInit() == 0, "Receipt export runtime must initialize.");
        OnPlayerConnect(0, &playerAddress, nullptr, nullptr, 0, nullptr, 0);
        OnClientEnterWorld(&fakeClient);
        for (int frame = 0; frame < 5; ++frame) OnFrame();
        g_logs.clear();
        const auto health = std::find_if(g_registered_commands.begin(), g_registered_commands.end(),
            [](const RegisteredCommand& command) { return command.Name == "portalpluginhealth"; });
        AssertTrue(health != g_registered_commands.end(), "Receipt health command must exist.");
        g_command_invoker_slot = -1;
        health->Handler();
        const std::string expected = "credentialReceiptPresent=true";
        AssertTrue(g_receipt_header_sent && std::any_of(g_logs.begin(), g_logs.end(), [&](const auto& line) {
            return line.find(expected) != std::string::npos;
        }), "The adapter must expose only a structurally valid, current-nonce receipt for Agent MAC verification.");
        OnTerminate();
    }
    std::filesystem::remove(configPath);
    std::cout << "All plugin export tests passed.\n";
    return 0;
}
