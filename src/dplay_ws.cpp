#include <emscripten.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <deque>
#include <vector>
#include <string>
#include "../include/dplay.h"

namespace {

struct WsRoomInfo {
    std::string id;
    std::string name;
    DWORD players;
    DWORD maxPlayers;
    GUID guid;
};

struct WsPacket {
    DPID fromId;
    DPID toId;
    std::vector<uint8_t> data;
};

struct WsPlayerInfo {
    DPID id;
    std::string name;
};

// Trạng thái dùng chung cho FakeDirectPlay3
static std::vector<WsRoomInfo> g_rooms;
static std::vector<WsPlayerInfo> g_players;
static std::deque<WsPacket> g_rxQueue;
static DPID g_myPlayerId = 0;
static DPID g_hostPlayerId = 0;
static bool g_wsConnected = false;
static bool g_inSession = false;
static std::string g_currentRoomId;
static std::string g_currentRoomName;

// Tạo GUID giả định danh 1 phòng từ roomId string (vd "r1")
static GUID makeRoomGuid(const std::string& roomId) {
    GUID g;
    memset(&g, 0, sizeof(g));
    g.Data1 = 0x524F5231; // "ROR1"
    size_t len = roomId.size();
    if (len > 8) len = 8;
    memcpy(g.Data4, roomId.data(), len);
    return g;
}

static std::string guidToRoomId(const GUID& g) {
    char buf[9];
    memcpy(buf, g.Data4, 8);
    buf[8] = '\0';
    return std::string(buf);
}

// ============================================================================
// Cầu nối JS WebSocket (Emscripten) tới /ws-ror
// ============================================================================
EM_JS(void, ws_ror_connect, (), {
    if (Module._rorWs && (Module._rorWs.readyState === 0 || Module._rorWs.readyState === 1)) {
        return;
    }
    var proto = (window.location.protocol === 'https:') ? 'wss:' : 'ws:';
    var url = proto + '//' + window.location.host + '/ws-ror';
    var ws = new WebSocket(url);
    ws.binaryType = 'arraybuffer';
    Module._rorWs = ws;

    ws.onopen = function() {
        _ror_on_ws_open();
        ws.send(JSON.stringify({ t: 'ror_list' }));
    };

    ws.onclose = function() {
        _ror_on_ws_close();
    };

    ws.onmessage = function(ev) {
        if (typeof ev.data === 'string') {
            try {
                var msg = JSON.parse(ev.data);
                if (msg.t === 'ror_rooms' && Array.isArray(msg.rooms)) {
                    _ror_on_rooms_clear();
                    for (var i = 0; i < msg.rooms.length; i++) {
                        var r = msg.rooms[i];
                        var idPtr = stringToNewUTF8(r.id || '');
                        var namePtr = stringToNewUTF8(r.name || '');
                        _ror_on_room_add(idPtr, namePtr, r.players || 1, r.maxPlayers || 8);
                        _free(idPtr);
                        _free(namePtr);
                    }
                } else if (msg.t === 'ror_joined') {
                    var roomIdPtr = stringToNewUTF8(msg.roomId || '');
                    var roomNamePtr = stringToNewUTF8(msg.roomName || '');
                    _ror_on_joined(roomIdPtr, roomNamePtr, msg.you || 0, msg.hostId || 0);
                    _free(roomIdPtr);
                    _free(roomNamePtr);
                    if (Array.isArray(msg.players)) {
                        for (var j = 0; j < msg.players.length; j++) {
                            var p = msg.players[j];
                            var pNamePtr = stringToNewUTF8(p.name || 'Player');
                            _ror_on_player_joined(p.id || 0, pNamePtr);
                            _free(pNamePtr);
                        }
                    }
                } else if (msg.t === 'ror_player_joined') {
                    var pnPtr = stringToNewUTF8(msg.name || 'Player');
                    _ror_on_player_joined(msg.id || 0, pnPtr);
                    _free(pnPtr);
                } else if (msg.t === 'ror_player_left') {
                    _ror_on_player_left(msg.id || 0);
                } else if (msg.t === 'ror_room_closed') {
                    _ror_on_room_closed();
                }
            } catch (e) {}
        } else if (ev.data instanceof ArrayBuffer) {
            var u8 = new Uint8Array(ev.data);
            if (u8.length < 4) return;
            var ptr = _malloc(u8.length);
            HEAPU8.set(u8, ptr);
            _ror_on_binary(ptr, u8.length);
            _free(ptr);
        }
    };
});

EM_JS(void, ws_ror_send_json, (const char* jsonStr), {
    var ws = Module._rorWs;
    if (ws && ws.readyState === 1) {
        ws.send(UTF8ToString(jsonStr));
    }
});

EM_JS(void, ws_ror_send_binary, (uint32_t destId, const uint8_t* data, uint32_t len), {
    var ws = Module._rorWs;
    if (!ws || ws.readyState !== 1) return;
    var out = new Uint8Array(4 + len);
    var dv = new DataView(out.buffer);
    dv.setUint32(0, destId, true); // little-endian
    if (len > 0 && data) {
        out.set(HEAPU8.subarray(data, data + len), 4);
    }
    ws.send(out.buffer);
});

} // namespace

// Callback từ JS gọi vào C++
extern "C" {

EMSCRIPTEN_KEEPALIVE void ror_on_ws_open() {
    g_wsConnected = true;
}

EMSCRIPTEN_KEEPALIVE void ror_on_ws_close() {
    g_wsConnected = false;
    g_inSession = false;
}

EMSCRIPTEN_KEEPALIVE void ror_on_rooms_clear() {
    g_rooms.clear();
}

EMSCRIPTEN_KEEPALIVE void ror_on_room_add(const char* id, const char* name, int players, int maxPlayers) {
    WsRoomInfo info;
    info.id = id ? id : "";
    info.name = name ? name : "RoR Room";
    info.players = (DWORD)players;
    info.maxPlayers = (DWORD)maxPlayers;
    info.guid = makeRoomGuid(info.id);
    g_rooms.push_back(info);
}

EMSCRIPTEN_KEEPALIVE void ror_on_joined(const char* roomId, const char* roomName, int you, int hostId) {
    g_currentRoomId = roomId ? roomId : "";
    g_currentRoomName = roomName ? roomName : "";
    g_myPlayerId = (DPID)you;
    g_hostPlayerId = (DPID)hostId;
    g_players.clear();
    g_inSession = true;
}

EMSCRIPTEN_KEEPALIVE void ror_on_player_joined(int id, const char* name) {
    DPID pid = (DPID)id;
    for (auto& p : g_players) {
        if (p.id == pid) return;
    }
    WsPlayerInfo p;
    p.id = pid;
    p.name = name ? name : "Player";
    g_players.push_back(p);
}

EMSCRIPTEN_KEEPALIVE void ror_on_player_left(int id) {
    DPID pid = (DPID)id;
    for (auto it = g_players.begin(); it != g_players.end(); ++it) {
        if (it->id == pid) {
            g_players.erase(it);
            break;
        }
    }
}

EMSCRIPTEN_KEEPALIVE void ror_on_room_closed() {
    g_inSession = false;
    g_players.clear();
}

EMSCRIPTEN_KEEPALIVE void ror_on_binary(const uint8_t* ptr, int len) {
    if (len < 4) return;
    DPID fromId = 0;
    memcpy(&fromId, ptr, 4);
    WsPacket pkt;
    pkt.fromId = fromId;
    pkt.toId = g_myPlayerId;
    pkt.data.assign(ptr + 4, ptr + len);
    g_rxQueue.push_back(std::move(pkt));
}

} // extern "C"

// ============================================================================
// FakeDirectPlay3 implementing IDirectPlay3
// ============================================================================
static const GUID kWsProviderGuid = {
    0x524f5257, 0x5331, 0x4000, { 0x80, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01 }
};

class FakeDirectPlay3 : public IDirectPlay3 {
public:
    FakeDirectPlay3() : refCount_(1) {}
    virtual ~FakeDirectPlay3() {}

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, LPVOID* ppvObj) override {
        if (!ppvObj) return DPERR_INVALIDPARAMS;
        *ppvObj = this;
        AddRef();
        return DP_OK;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return ++refCount_; }
    ULONG STDMETHODCALLTYPE Release() override {
        if (--refCount_ == 0) { delete this; return 0; }
        return refCount_;
    }

    HRESULT STDMETHODCALLTYPE AddPlayerToGroup(DPID, DPID) override { return DP_OK; }
    HRESULT STDMETHODCALLTYPE Close() override {
        ws_ror_send_json("{\"t\":\"ror_leave\"}");
        g_inSession = false;
        g_players.clear();
        return DP_OK;
    }
    HRESULT STDMETHODCALLTYPE CreateGroup(LPDPID, LPDPNAME, LPVOID, DWORD, DWORD) override { return DP_OK; }
    HRESULT STDMETHODCALLTYPE CreatePlayer(LPDPID lpidPlayer, LPDPNAME lpPlayerName, HANDLE, LPVOID, DWORD, DWORD) override {
        if (lpidPlayer) *lpidPlayer = g_myPlayerId ? g_myPlayerId : 1;
        return DP_OK;
    }
    HRESULT STDMETHODCALLTYPE DeletePlayerFromGroup(DPID, DPID) override { return DP_OK; }
    HRESULT STDMETHODCALLTYPE DestroyGroup(DPID) override { return DP_OK; }
    HRESULT STDMETHODCALLTYPE DestroyPlayer(DPID) override { return DP_OK; }
    HRESULT STDMETHODCALLTYPE EnumGroupPlayers(DPID, LPGUID, LPDPENUMPLAYERSCALLBACK2, LPVOID, DWORD) override { return DP_OK; }
    HRESULT STDMETHODCALLTYPE EnumGroups(LPGUID, LPDPENUMPLAYERSCALLBACK2, LPVOID, DWORD) override { return DP_OK; }
    HRESULT STDMETHODCALLTYPE EnumPlayers(LPGUID, LPDPENUMPLAYERSCALLBACK2 lpEnumPlayersCallback2, LPVOID lpContext, DWORD) override {
        if (!lpEnumPlayersCallback2) return DPERR_INVALIDPARAMS;
        for (const auto& p : g_players) {
            DPNAME name;
            memset(&name, 0, sizeof(name));
            name.dwSize = sizeof(name);
            name.lpszShortNameA = const_cast<char*>(p.name.c_str());
            DWORD flags = (p.id == g_hostPlayerId) ? DPPLAYER_SPECTATOR : 0;
            if (!lpEnumPlayersCallback2(p.id, DPPLAYERTYPE_PLAYER, &name, flags, lpContext)) break;
        }
        return DP_OK;
    }
    HRESULT STDMETHODCALLTYPE EnumSessions(LPDPSESSIONDESC2, DWORD, LPDPENUMSESSIONSCALLBACK2 lpEnumSessionsCallback2, LPVOID lpContext, DWORD) override {
        ws_ror_connect();
        ws_ror_send_json("{\"t\":\"ror_list\"}");
        if (!lpEnumSessionsCallback2) return DP_OK;
        for (const auto& r : g_rooms) {
            DPSESSIONDESC2 desc;
            memset(&desc, 0, sizeof(desc));
            desc.dwSize = sizeof(desc);
            desc.guidInstance = r.guid;
            desc.dwMaxPlayers = r.maxPlayers;
            desc.dwCurrentPlayers = r.players;
            desc.lpszSessionNameA = const_cast<char*>(r.name.c_str());
            if (!lpEnumSessionsCallback2(&desc, nullptr, 0, lpContext)) break;
        }
        return DP_OK;
    }
    HRESULT STDMETHODCALLTYPE GetCaps(LPDPCAPS lpDPCaps, DWORD) override {
        if (!lpDPCaps) return DPERR_INVALIDPARAMS;
        memset(lpDPCaps, 0, sizeof(*lpDPCaps));
        lpDPCaps->dwSize = sizeof(*lpDPCaps);
        lpDPCaps->dwMaxPlayers = 8;
        lpDPCaps->dwMaxBufferSize = 65536;
        return DP_OK;
    }
    HRESULT STDMETHODCALLTYPE GetGroupData(DPID, LPVOID, LPDWORD, DWORD) override { return DP_OK; }
    HRESULT STDMETHODCALLTYPE GetGroupName(DPID, LPVOID, LPDWORD) override { return DP_OK; }
    HRESULT STDMETHODCALLTYPE GetMessageCount(DPID, LPDWORD lpdwCount) override {
        if (lpdwCount) *lpdwCount = (DWORD)g_rxQueue.size();
        return DP_OK;
    }
    HRESULT STDMETHODCALLTYPE GetPlayerAddress(DPID, LPVOID, LPDWORD) override { return DP_OK; }
    HRESULT STDMETHODCALLTYPE GetPlayerCaps(DPID, LPDPCAPS lpDPCaps, DWORD) override { return GetCaps(lpDPCaps, 0); }
    HRESULT STDMETHODCALLTYPE GetPlayerData(DPID, LPVOID, LPDWORD, DWORD) override { return DP_OK; }
    HRESULT STDMETHODCALLTYPE GetPlayerName(DPID, LPVOID, LPDWORD) override { return DP_OK; }
    HRESULT STDMETHODCALLTYPE GetSessionDesc(LPVOID lpData, LPDWORD lpdwDataSize) override {
        if (!lpdwDataSize) return DPERR_INVALIDPARAMS;
        if (*lpdwDataSize < sizeof(DPSESSIONDESC2)) { *lpdwDataSize = sizeof(DPSESSIONDESC2); return DPERR_BUFFERTOOSMALL; }
        DPSESSIONDESC2* desc = (DPSESSIONDESC2*)lpData;
        memset(desc, 0, sizeof(*desc));
        desc->dwSize = sizeof(*desc);
        desc->dwMaxPlayers = 8;
        desc->dwCurrentPlayers = (DWORD)g_players.size();
        desc->guidInstance = makeRoomGuid(g_currentRoomId);
        return DP_OK;
    }
    HRESULT STDMETHODCALLTYPE Initialize(LPGUID) override {
        ws_ror_connect();
        return DP_OK;
    }
    HRESULT STDMETHODCALLTYPE Open(LPDPSESSIONDESC2 lpsd, DWORD dwFlags) override {
        ws_ror_connect();
        char buf[512];
        if (dwFlags & DPOPEN_CREATE) {
            const char* rname = (lpsd && lpsd->lpszSessionNameA) ? lpsd->lpszSessionNameA : "RoR Game";
            int maxP = (lpsd && lpsd->dwMaxPlayers >= 2) ? (int)lpsd->dwMaxPlayers : 8;
            snprintf(buf, sizeof(buf), "{\"t\":\"ror_create\",\"roomName\":\"%s\",\"playerName\":\"Host\",\"maxPlayers\":%d}", rname, maxP);
            ws_ror_send_json(buf);
            return DP_OK;
        }
        if (dwFlags & DPOPEN_JOIN) {
            std::string rid = lpsd ? guidToRoomId(lpsd->guidInstance) : "";
            snprintf(buf, sizeof(buf), "{\"t\":\"ror_join\",\"roomId\":\"%s\",\"playerName\":\"Player\"}", rid.c_str());
            ws_ror_send_json(buf);
            return DP_OK;
        }
        return DP_OK;
    }
    HRESULT STDMETHODCALLTYPE Receive(LPDPID lpidFrom, LPDPID lpidTo, DWORD, LPVOID lpData, LPDWORD lpdwDataSize) override {
        if (g_rxQueue.empty()) return DPERR_NOMESSAGES;
        WsPacket& pkt = g_rxQueue.front();
        if (lpdwDataSize && *lpdwDataSize < pkt.data.size()) {
            *lpdwDataSize = (DWORD)pkt.data.size();
            return DPERR_BUFFERTOOSMALL;
        }
        if (lpidFrom) *lpidFrom = pkt.fromId;
        if (lpidTo) *lpidTo = pkt.toId;
        if (lpData && !pkt.data.empty()) memcpy(lpData, pkt.data.data(), pkt.data.size());
        if (lpdwDataSize) *lpdwDataSize = (DWORD)pkt.data.size();
        g_rxQueue.pop_front();
        return DP_OK;
    }
    HRESULT STDMETHODCALLTYPE Send(DPID, DPID idTo, DWORD, LPVOID lpData, DWORD dwDataSize) override {
        uint32_t dest = (idTo == DPID_ALLPLAYERS) ? 0 : (uint32_t)idTo;
        ws_ror_send_binary(dest, (const uint8_t*)lpData, (uint32_t)dwDataSize);
        return DP_OK;
    }
    HRESULT STDMETHODCALLTYPE SetGroupData(DPID, LPVOID, DWORD, DWORD) override { return DP_OK; }
    HRESULT STDMETHODCALLTYPE SetGroupName(DPID, LPDPNAME, DWORD) override { return DP_OK; }
    HRESULT STDMETHODCALLTYPE SetPlayerData(DPID, LPVOID, DWORD, DWORD) override { return DP_OK; }
    HRESULT STDMETHODCALLTYPE SetPlayerName(DPID, LPDPNAME, DWORD) override { return DP_OK; }
    HRESULT STDMETHODCALLTYPE SetSessionDesc(LPDPSESSIONDESC2, DWORD) override { return DP_OK; }

    // IDirectPlay3 methods
    HRESULT STDMETHODCALLTYPE AddGroupToGroup(DPID, DPID) override { return DP_OK; }
    HRESULT STDMETHODCALLTYPE CreateGroupInGroup(DPID, LPDPID, LPDPNAME, LPVOID, DWORD, DWORD) override { return DP_OK; }
    HRESULT STDMETHODCALLTYPE DeleteGroupFromGroup(DPID, DPID) override { return DP_OK; }
    HRESULT STDMETHODCALLTYPE EnumConnections(LPCGUID, LPDPENUMCONNECTIONSCALLBACK lpEnumCallback, LPVOID lpContext, DWORD) override {
        if (!lpEnumCallback) return DPERR_INVALIDPARAMS;
        DPNAME name;
        memset(&name, 0, sizeof(name));
        name.dwSize = sizeof(name);
        name.lpszShortNameA = const_cast<char*>("Node.js WebSocket Server (Render)");
        lpEnumCallback(&kWsProviderGuid, nullptr, 0, &name, 0, lpContext);
        return DP_OK;
    }
    HRESULT STDMETHODCALLTYPE EnumGroupsInGroup(DPID, LPGUID, LPDPENUMPLAYERSCALLBACK2, LPVOID, DWORD) override { return DP_OK; }
    HRESULT STDMETHODCALLTYPE GetGroupConnectionSettings(DWORD, DPID, LPVOID, LPDWORD) override { return DP_OK; }
    HRESULT STDMETHODCALLTYPE InitializeConnection(LPVOID, DWORD) override {
        ws_ror_connect();
        return DP_OK;
    }
    HRESULT STDMETHODCALLTYPE SecureOpen(LPCDPSESSIONDESC2, DWORD, LPCDPSECURITYDESC, LPCDPCREDENTIALS) override { return DP_OK; }
    HRESULT STDMETHODCALLTYPE SendChatMessage(DPID, DPID, DWORD, LPDPCHAT) override { return DP_OK; }
    HRESULT STDMETHODCALLTYPE SetGroupConnectionSettings(DWORD, DPID, LPDPLCONNECTION, DWORD) override { return DP_OK; }
    HRESULT STDMETHODCALLTYPE StartSession(DWORD, DPID) override { return DP_OK; }
    HRESULT STDMETHODCALLTYPE GetGroupFlags(DPID, LPDWORD) override { return DP_OK; }
    HRESULT STDMETHODCALLTYPE GetGroupParent(DPID, LPDPID) override { return DP_OK; }
    HRESULT STDMETHODCALLTYPE GetPlayerAccount(DPID, DWORD, LPVOID, LPDWORD) override { return DP_OK; }
    HRESULT STDMETHODCALLTYPE GetPlayerFlags(DPID, LPDWORD) override { return DP_OK; }
    HRESULT STDMETHODCALLTYPE GetPlayerOwner(DPID, LPDPID) override { return DP_OK; }
    HRESULT STDMETHODCALLTYPE GetGroupOwner(DPID, LPDPID) override { return DP_OK; }
    HRESULT STDMETHODCALLTYPE SetGroupOwner(DPID, DPID) override { return DP_OK; }
    HRESULT STDMETHODCALLTYPE SetPlayerOwner(DPID, DPID) override { return DP_OK; }
    HRESULT STDMETHODCALLTYPE SendEx(DPID from, DPID to, DWORD flags, LPVOID data, DWORD size, DWORD, DWORD, LPVOID, LPDWORD) override {
        return Send(from, to, flags, data, size);
    }
    HRESULT STDMETHODCALLTYPE GetMessageQueue(DPID, DPID, DWORD, LPDWORD lpdwNumMsgs, LPDWORD) override {
        return GetMessageCount(0, lpdwNumMsgs);
    }
    HRESULT STDMETHODCALLTYPE CancelMessage(DWORD, DWORD) override { return DP_OK; }
    HRESULT STDMETHODCALLTYPE CancelPriority(DWORD, DWORD, DWORD) override { return DP_OK; }

private:
    ULONG refCount_;
};

// Factory dùng để gắn vào nơi tạo DirectPlay trong com_hand.cpp
extern "C" IDirectPlay3* CreateWebSocketDirectPlay3() {
    return new FakeDirectPlay3();
}
