#include <emscripten.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include "dplay.h"

namespace {

static const int MAX_WS_ROOMS = 64;
static const int MAX_WS_PLAYERS = 16;
static const int MAX_WS_PACKETS = 1024;
static const int MAX_WS_PKT_SIZE = 4096;

#ifndef DPSYS_CREATEPLAYERORGROUP
#define DPSYS_CREATEPLAYERORGROUP 0x0003
#endif
#ifndef DPID_SYSMSG
#define DPID_SYSMSG 0
#endif
#ifndef DPRECEIVE_PEEK
#define DPRECEIVE_PEEK 0x00000008
#endif

static bool g_dpLog = false;

extern "C" EMSCRIPTEN_KEEPALIVE void ror_set_dp_log(int on) {
    g_dpLog = (on != 0);
}

#define DP_LOG(...) \
    do { \
        if (g_dpLog) { \
            emscripten_log(EM_LOG_WARN, __VA_ARGS__); \
        } \
    } while (0)

struct WsRoomInfo {
    char id[32];
    char name[128];
    DWORD players;
    DWORD maxPlayers;
    GUID guid;
};

struct WsPacket {
    DPID fromId;
    DPID toId;
    int len;
    uint8_t data[MAX_WS_PKT_SIZE];
};

struct WsPlayerInfo {
    DPID id;
    char name[64];
};

static WsRoomInfo g_rooms[MAX_WS_ROOMS];
static int g_roomCount = 0;

static WsPlayerInfo g_players[MAX_WS_PLAYERS];
static int g_playerCount = 0;

static WsPacket g_rxQueue[MAX_WS_PACKETS];
static int g_rxHead = 0;
static int g_rxTail = 0;
static int g_rxCount = 0;

static DPID g_myPlayerId = 0;
static DPID g_localPlayerId = 0;
static DPID g_hostPlayerId = 0;
static bool g_wsConnected = false;
static bool g_inSession = false;
static bool g_isCreatingHost = false;
static char g_currentRoomId[32] = "";
static char g_currentRoomName[128] = "";

static void copyStr(char* dst, size_t dstSize, const char* src) {
    if (!dst || dstSize == 0) return;
    if (!src) {
        dst[0] = '\0';
        return;
    }
    strncpy(dst, src, dstSize - 1);
    dst[dstSize - 1] = '\0';
}

static GUID makeRoomGuid(const char* roomId) {
    GUID g;
    memset(&g, 0, sizeof(g));
    g.Data1 = 0x524F5231; // "ROR1"
    if (roomId) {
        size_t len = strlen(roomId);
        if (len > 8) len = 8;
        memcpy(g.Data4, roomId, len);
    }
    return g;
}

static void guidToRoomId(const GUID& g, char* out, size_t outSize) {
    if (outSize == 0) return;
    char buf[9];
    memcpy(buf, g.Data4, 8);
    buf[8] = '\0';
    copyStr(out, outSize, buf);
}

static char g_sysPlayerNames[MAX_WS_PLAYERS][64];
static int g_sysPlayerNameIdx = 0;

static uint8_t g_playerDataPool[8][4096];
static int g_playerDataSlot = 0;

static void resetRxQueue() {
    g_rxHead = 0;
    g_rxTail = 0;
    g_rxCount = 0;
    g_playerDataSlot = 0;
}

static void enqueueSetPlayerDataSysMsg(DPID playerId, const uint8_t* data, DWORD len) {
    if (g_rxCount >= MAX_WS_PACKETS || !data || len == 0) return;
    if (len > sizeof(g_playerDataPool[0])) len = (DWORD)sizeof(g_playerDataPool[0]);
    uint8_t* slot = g_playerDataPool[g_playerDataSlot % 8];
    g_playerDataSlot++;
    memcpy(slot, data, len);

    WsPacket& pkt = g_rxQueue[g_rxTail];
    pkt.fromId = DPID_SYSMSG;
    pkt.toId = g_localPlayerId ? g_localPlayerId : g_myPlayerId;
    memset(pkt.data, 0, sizeof(pkt.data));

    DPMSG_SETPLAYERORGROUPDATA msg;
    memset(&msg, 0, sizeof(msg));
    msg.dwType = DPSYS_SETPLAYERORGROUPDATA;
    msg.dwPlayerType = DPPLAYERTYPE_PLAYER;
    msg.dpId = playerId;
    msg.lpData = slot;
    msg.dwDataSize = len;

    memcpy(pkt.data, &msg, sizeof(msg));
    pkt.len = (int)sizeof(msg);
    g_rxTail = (g_rxTail + 1) % MAX_WS_PACKETS;
    ++g_rxCount;
}

static void enqueueCreatePlayerSysMsg(DPID newPlayerId, const char* name) {
    if (g_rxCount >= MAX_WS_PACKETS) return;
    WsPacket& pkt = g_rxQueue[g_rxTail];
    pkt.fromId = DPID_SYSMSG;
    pkt.toId = g_localPlayerId ? g_localPlayerId : 1;

    char* safeName = g_sysPlayerNames[g_sysPlayerNameIdx % MAX_WS_PLAYERS];
    g_sysPlayerNameIdx++;
    copyStr(safeName, 64, (name && name[0]) ? name : "Player");

    memset(pkt.data, 0, sizeof(pkt.data));

    DPMSG_CREATEPLAYERORGROUP msg;
    memset(&msg, 0, sizeof(msg));
    msg.dwType = DPSYS_CREATEPLAYERORGROUP;
    msg.dwPlayerType = DPPLAYERTYPE_PLAYER;
    msg.dpId = newPlayerId;
    msg.dwCurrentPlayers = (DWORD)g_playerCount;
    msg.dpnName.dwSize = sizeof(DPNAME);
    msg.dpnName.lpszShortNameA = safeName;
    msg.dpnName.lpszLongNameA = safeName;
    msg.dpIdParent = 0;
    msg.dwFlags = 0;

    memcpy(pkt.data, &msg, sizeof(msg));
    pkt.len = (int)sizeof(msg);

    g_rxTail = (g_rxTail + 1) % MAX_WS_PACKETS;
    ++g_rxCount;
    DP_LOG("[DP] enqueue SYS CREATEPLAYER id=%u name='%s' total=%u size=%d",
           (unsigned)newPlayerId, safeName, (unsigned)g_playerCount, pkt.len);
}

static void enqueueDestroyPlayerSysMsg(DPID playerId) {
    if (g_rxCount >= MAX_WS_PACKETS) return;
    WsPacket& pkt = g_rxQueue[g_rxTail];
    pkt.fromId = DPID_SYSMSG;
    pkt.toId = g_localPlayerId ? g_localPlayerId : 1;
    memset(pkt.data, 0, sizeof(pkt.data));

    DPMSG_DESTROYPLAYERORGROUP msg;
    memset(&msg, 0, sizeof(msg));
    msg.dwType = DPSYS_DESTROYPLAYERORGROUP;
    msg.dwPlayerType = DPPLAYERTYPE_PLAYER;
    msg.dpId = playerId;

    memcpy(pkt.data, &msg, sizeof(msg));
    pkt.len = (int)sizeof(msg);

    g_rxTail = (g_rxTail + 1) % MAX_WS_PACKETS;
    ++g_rxCount;
    DP_LOG("[DP] enqueue SYS DESTROYPLAYER id=%u size=%d",
           (unsigned)playerId, pkt.len);
}

// ============================================================================
// Cầu nối JS WebSocket (Emscripten) tới /ws-ror
// Có hàng đợi _rorWsQueue để không rơi gói ror_create / ror_join
// ============================================================================
EM_JS(void, ws_ror_connect, (), {
    function dpLog() {
        if (typeof window !== 'undefined' && window.__ROR_DP_LOG) {
            var args = Array.prototype.slice.call(arguments);
            args.unshift('[DP]');
            console.warn.apply(console, args);
        }
    }
    if (!Module._rorWsQueue) Module._rorWsQueue = [];
    if (Module._rorWs && (Module._rorWs.readyState === 0 || Module._rorWs.readyState === 1)) {
        return;
    }
    var proto = (window.location.protocol === 'https:') ? 'wss:' : 'ws:';
    var url = proto + '//' + window.location.host + '/ws-ror';
    var ws = new WebSocket(url);
    ws.binaryType = 'arraybuffer';
    Module._rorWs = ws;

    function safeMalloc(n) {
        if (typeof _malloc === 'function') return _malloc(n);
        if (Module._malloc) return Module._malloc(n);
        if (typeof stackAlloc === 'function') return stackAlloc(n);
        return 0;
    }
    function callWithStr(fn, args) {
        var sp = stackSave();
        try {
            var mapped = args.map(function(a) {
                return (typeof a === 'string') ? stringToUTF8OnStack(a) : a;
            });
            fn.apply(null, mapped);
        } finally {
            stackRestore(sp);
        }
    }

    ws.onopen = function() {
        _ror_on_ws_open();
        ws.send(JSON.stringify({ t: 'ror_list' }));
        if (Array.isArray(Module._rorWsQueue)) {
            while (Module._rorWsQueue.length > 0) {
                var item = Module._rorWsQueue.shift();
                ws.send(item);
            }
        }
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
                        callWithStr(_ror_on_room_add, [r.id || '', r.name || '', r.players || 1, r.maxPlayers || 8]);
                    }
                } else if (msg.t === 'ror_joined') {
                    callWithStr(_ror_on_joined, [msg.roomId || '', msg.roomName || '', msg.you || 0, msg.hostId || 0]);
                    if (Array.isArray(msg.players)) {
                        for (var j = 0; j < msg.players.length; j++) {
                            var p = msg.players[j];
                            callWithStr(_ror_on_player_joined, [p.id || 0, p.name || 'Player']);
                        }
                    }
                } else if (msg.t === 'ror_player_joined') {
                    callWithStr(_ror_on_player_joined, [msg.id || 0, msg.name || 'Player']);
                } else if (msg.t === 'ror_player_left') {
                    _ror_on_player_left(msg.id || 0);
                } else if (msg.t === 'ror_room_closed') {
                    _ror_on_room_closed();
                } else if (msg.t === 'ror_error') {
                    dpLog('ror_error:', msg.error || msg);
                }
            } catch (e) {
                console.error('[DP] ws parse error:', e);
            }
        } else if (ev.data instanceof ArrayBuffer) {
            var u8 = new Uint8Array(ev.data);
            if (u8.length < 4) return;
            var sp = stackSave();
            try {
                var ptr = (typeof stackAlloc === 'function') ? stackAlloc(u8.length) : safeMalloc(u8.length);
                if (!ptr) return;
                HEAPU8.set(u8, ptr);
                _ror_on_binary(ptr, u8.length);
            } finally {
                stackRestore(sp);
            }
        }
    };
});

EM_JS(void, ws_ror_send_json, (const char* jsonStr), {
    var text = UTF8ToString(jsonStr);
    if (!Module._rorWsQueue) Module._rorWsQueue = [];
    var ws = Module._rorWs;
    if (ws && ws.readyState === 1) {
        ws.send(text);
    } else {
        Module._rorWsQueue.push(text);
    }
});

EM_JS(void, ws_ror_send_binary, (uint32_t destId, const uint8_t* data, uint32_t len), {
    var total = 4 + len;
    if (!Module._rorTxBuf || Module._rorTxBuf.length < total) {
        var cap = Math.max(total, 512);
        Module._rorTxBuf = new Uint8Array(cap);
        Module._rorTxView = new DataView(Module._rorTxBuf.buffer);
    }
    Module._rorTxView.setUint32(0, destId, true);
    if (len > 0 && data) {
        Module._rorTxBuf.set(HEAPU8.subarray(data, data + len), 4);
    }
    var ws = Module._rorWs;
    if (ws && ws.readyState === 1) {
        ws.send(Module._rorTxBuf.subarray(0, total));
    }
});

} // namespace

// Callback từ JS gọi vào C++
extern "C" {
void ror_sync_local_dpid(unsigned long newId, int isHost);

EMSCRIPTEN_KEEPALIVE void ror_on_ws_open() {
    g_wsConnected = true;
    DP_LOG("[DP] ws open");
}

EMSCRIPTEN_KEEPALIVE void ror_on_ws_close() {
    g_wsConnected = false;
    g_inSession = false;
    g_isCreatingHost = false;
    g_playerCount = 0;
    g_myPlayerId = 0;
    g_localPlayerId = 0;
    g_hostPlayerId = 0;
    resetRxQueue();
    DP_LOG("[DP] ws close");
}

EMSCRIPTEN_KEEPALIVE void ror_on_rooms_clear() {
    g_roomCount = 0;
}

EMSCRIPTEN_KEEPALIVE void ror_on_room_add(const char* id, const char* name, int players, int maxPlayers) {
    if (g_roomCount >= MAX_WS_ROOMS) return;
    WsRoomInfo& info = g_rooms[g_roomCount++];
    copyStr(info.id, sizeof(info.id), id ? id : "");
    copyStr(info.name, sizeof(info.name), name ? name : "RoR Room");
    info.players = (DWORD)players;
    info.maxPlayers = (DWORD)maxPlayers;
    info.guid = makeRoomGuid(info.id);
}

EMSCRIPTEN_KEEPALIVE void ror_on_joined(const char* roomId, const char* roomName, int you, int hostId) {
    copyStr(g_currentRoomId, sizeof(g_currentRoomId), roomId ? roomId : "");
    copyStr(g_currentRoomName, sizeof(g_currentRoomName), roomName ? roomName : "");
    g_myPlayerId = (DPID)you;
    g_hostPlayerId = (DPID)hostId;
    g_inSession = true;
    if (you > 0) {
        g_localPlayerId = (DPID)you;
        ror_sync_local_dpid((unsigned long)g_localPlayerId, (int)(g_isCreatingHost || you == hostId));
    }
    DP_LOG("[DP] ror_on_joined room='%s' name='%s' you=%d host=%d local=%u",
           g_currentRoomId, g_currentRoomName, you, hostId, (unsigned)g_localPlayerId);
}

EMSCRIPTEN_KEEPALIVE void ror_on_player_joined(int id, const char* name) {
    DPID pid = (DPID)id;
    for (int i = 0; i < g_playerCount; ++i) {
        if (g_players[i].id == pid) {
            copyStr(g_players[i].name, sizeof(g_players[i].name), name ? name : "Player");
            return;
        }
    }
    if (g_playerCount >= MAX_WS_PLAYERS) return;
    WsPlayerInfo& p = g_players[g_playerCount++];
    p.id = pid;
    copyStr(p.name, sizeof(p.name), name ? name : "Player");
    DP_LOG("[DP] ror_on_player_joined id=%d name='%s' total=%d",
           id, p.name, g_playerCount);

    if (g_inSession && pid != g_myPlayerId) {
        DP_LOG("[DP] DEBUG MAP: isHost=%d myId=%u hostId=%u pid=%u -> mappedId=%u",
               (int)g_isCreatingHost, (unsigned)g_myPlayerId, (unsigned)g_hostPlayerId,
               (unsigned)pid, (unsigned)pid);
        enqueueCreatePlayerSysMsg(pid, p.name);
    }
}

EMSCRIPTEN_KEEPALIVE void ror_on_player_left(int id) {
    DPID pid = (DPID)id;
    for (int i = 0; i < g_playerCount; ++i) {
        if (g_players[i].id == pid) {
            for (int j = i; j < g_playerCount - 1; ++j) {
                g_players[j] = g_players[j + 1];
            }
            --g_playerCount;
            break;
        }
    }
    if (g_inSession && pid != 0 && pid != g_myPlayerId) {
        enqueueDestroyPlayerSysMsg(pid);
    }
}

EMSCRIPTEN_KEEPALIVE void ror_on_room_closed() {
    g_inSession = false;
    g_isCreatingHost = false;
    g_playerCount = 0;
    g_myPlayerId = 0;
    g_localPlayerId = 0;
    g_hostPlayerId = 0;
    resetRxQueue();
    DP_LOG("[DP] ror_on_room_closed");
}

EMSCRIPTEN_KEEPALIVE void ror_on_binary(const uint8_t* ptr, int len) {
    if (!g_inSession || len < 4) return;
    if (g_rxCount >= MAX_WS_PACKETS) {
        emscripten_log(EM_LOG_ERROR, "[DP] RX QUEUE FULL!");
        return;
    }
    int payloadLen = len - 4;
    DPID rawFrom = 0;
    memcpy(&rawFrom, ptr, 4);
    if (g_myPlayerId && rawFrom == g_myPlayerId) return;

    if (payloadLen >= 4 && ptr[4] == 0xFE && ptr[5] == 0xED && ptr[6] == 0xDA && ptr[7] == 0x7A) {
        DP_LOG("[DP] RX PlayerData from=%u size=%d", (unsigned)rawFrom, payloadLen - 4);
        enqueueSetPlayerDataSysMsg(rawFrom, ptr + 8, (DWORD)(payloadLen - 4));
        return;
    }

    if (payloadLen > MAX_WS_PKT_SIZE) payloadLen = MAX_WS_PKT_SIZE;
    WsPacket& pkt = g_rxQueue[g_rxTail];
    pkt.fromId = rawFrom;
    pkt.toId = g_localPlayerId ? g_localPlayerId : g_myPlayerId;
    pkt.len = payloadLen;
    if (payloadLen > 0) memcpy(pkt.data, ptr + 4, payloadLen);
    g_rxTail = (g_rxTail + 1) % MAX_WS_PACKETS;
    ++g_rxCount;
    DP_LOG("[DP] RX from=%u to=%u len=%d",
           (unsigned)pkt.fromId, (unsigned)pkt.toId, payloadLen);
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

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, LPVOID* ppvObj) {
        if (!ppvObj) return DPERR_INVALIDPARAMS;
        if (memcmp(&riid, &IID_IDirectPlay, sizeof(GUID)) == 0) {
            *ppvObj = 0;
            return (HRESULT)0x80004002L; // E_NOINTERFACE
        }
        *ppvObj = this;
        AddRef();
        return DP_OK;
    }
    ULONG STDMETHODCALLTYPE AddRef() { return ++refCount_; }
    ULONG STDMETHODCALLTYPE Release() {
        if (--refCount_ == 0) { delete this; return 0; }
        return refCount_;
    }

    HRESULT STDMETHODCALLTYPE AddPlayerToGroup(DPID, DPID) { return DP_OK; }
    HRESULT STDMETHODCALLTYPE Close() {
        DP_LOG("[DP] Close()");
        ws_ror_send_json("{\"t\":\"ror_leave\"}");
        g_inSession = false;
        g_isCreatingHost = false;
        g_playerCount = 0;
        g_myPlayerId = 0;
        g_localPlayerId = 0;
        g_hostPlayerId = 0;
        resetRxQueue();
        return DP_OK;
    }
    HRESULT STDMETHODCALLTYPE CreateGroup(LPDPID, LPDPNAME, LPVOID, DWORD, DWORD) { return DP_OK; }
    HRESULT STDMETHODCALLTYPE CreatePlayer(LPDPID lpidPlayer, LPDPNAME lpPlayerName, HANDLE, LPVOID, DWORD, DWORD) {
        DPID id = g_isCreatingHost ? 1 : 2;
        if (g_myPlayerId != 0) {
            id = g_myPlayerId;
        }
        g_localPlayerId = id;
        if (lpidPlayer) *lpidPlayer = id;
        const char* pname = (lpPlayerName && lpPlayerName->lpszShortNameA) ? lpPlayerName->lpszShortNameA : "Player";
        DP_LOG("[DP] CreatePlayer -> localId=%u serverId=%u name='%s' creatingHost=%d",
               (unsigned)id, (unsigned)g_myPlayerId, pname, (int)g_isCreatingHost);
        return DP_OK;
    }
    HRESULT STDMETHODCALLTYPE DeletePlayerFromGroup(DPID, DPID) { return DP_OK; }
    HRESULT STDMETHODCALLTYPE DestroyGroup(DPID) { return DP_OK; }
    HRESULT STDMETHODCALLTYPE DestroyPlayer(DPID) { return DP_OK; }
    HRESULT STDMETHODCALLTYPE EnumGroupPlayers(DPID, LPGUID, LPDPENUMPLAYERSCALLBACK2, LPVOID, DWORD) { return DP_OK; }
    HRESULT STDMETHODCALLTYPE EnumGroups(LPGUID, LPDPENUMPLAYERSCALLBACK2, LPVOID, DWORD) { return DP_OK; }
    HRESULT STDMETHODCALLTYPE EnumPlayers(LPGUID, LPDPENUMPLAYERSCALLBACK2 lpEnumPlayersCallback2, LPVOID lpContext, DWORD) {
        if (!lpEnumPlayersCallback2) return DPERR_INVALIDPARAMS;
        DP_LOG("[DP] EnumPlayers count=%d localId=%u serverId=%u hostId=%u",
               g_playerCount, (unsigned)g_localPlayerId, (unsigned)g_myPlayerId, (unsigned)g_hostPlayerId);
        for (int i = 0; i < g_playerCount; ++i) {
            const WsPlayerInfo& p = g_players[i];
            DPID mappedId = p.id;
            DPNAME name;
            memset(&name, 0, sizeof(name));
            name.dwSize = sizeof(name);
            name.lpszShortNameA = const_cast<char*>(p.name);
            if (!lpEnumPlayersCallback2(mappedId, DPPLAYERTYPE_PLAYER, &name, 0, lpContext)) break;
        }
        return DP_OK;
    }
    HRESULT STDMETHODCALLTYPE EnumSessions(LPDPSESSIONDESC2, DWORD, LPDPENUMSESSIONSCALLBACK2 lpEnumSessionsCallback2, LPVOID lpContext, DWORD) {
        ws_ror_connect();
        ws_ror_send_json("{\"t\":\"ror_list\"}");
        if (!lpEnumSessionsCallback2) return DP_OK;
        for (int i = 0; i < g_roomCount; ++i) {
            const WsRoomInfo& r = g_rooms[i];
            DPSESSIONDESC2 desc;
            memset(&desc, 0, sizeof(desc));
            desc.dwSize = sizeof(desc);
            desc.guidInstance = r.guid;
            desc.dwMaxPlayers = r.maxPlayers;
            desc.dwCurrentPlayers = r.players;
            desc.lpszSessionNameA = const_cast<char*>(r.name);
            if (!lpEnumSessionsCallback2(&desc, 0, 0, lpContext)) break;
        }
        return DP_OK;
    }
    HRESULT STDMETHODCALLTYPE GetCaps(LPDPCAPS lpDPCaps, DWORD) {
        if (!lpDPCaps) return DPERR_INVALIDPARAMS;
        memset(lpDPCaps, 0, sizeof(*lpDPCaps));
        lpDPCaps->dwSize = sizeof(*lpDPCaps);
        lpDPCaps->dwFlags = DPCAPS_GUARANTEEDSUPPORTED |
                            (g_isCreatingHost || (g_myPlayerId != 0 && g_myPlayerId == g_hostPlayerId)
                                ? DPCAPS_ISHOST : 0);
        lpDPCaps->dwMaxPlayers = 8;
        lpDPCaps->dwMaxBufferSize = 65536;
        lpDPCaps->dwMaxLocalPlayers = 1;
        lpDPCaps->dwLatency = 100;
        lpDPCaps->dwTimeout = 5000;
        return DP_OK;
    }
    HRESULT STDMETHODCALLTYPE GetGroupData(DPID, LPVOID, LPDWORD, DWORD) { return DP_OK; }
    HRESULT STDMETHODCALLTYPE GetGroupName(DPID, LPVOID, LPDWORD) { return DP_OK; }
    HRESULT STDMETHODCALLTYPE GetMessageCount(DPID, LPDWORD lpdwCount) {
        if (lpdwCount) *lpdwCount = (DWORD)g_rxCount;
        return DP_OK;
    }
    HRESULT STDMETHODCALLTYPE GetPlayerAddress(DPID, LPVOID, LPDWORD) { return DP_OK; }
    HRESULT STDMETHODCALLTYPE GetPlayerCaps(DPID, LPDPCAPS lpDPCaps, DWORD) { return GetCaps(lpDPCaps, 0); }
    HRESULT STDMETHODCALLTYPE GetPlayerData(DPID idPlayer, LPVOID, LPDWORD, DWORD) {
        DP_LOG("[DP] GetPlayerData id=%u", (unsigned)idPlayer);
        return DP_OK;
    }
    HRESULT STDMETHODCALLTYPE GetPlayerName(DPID idPlayer, LPVOID lpData, LPDWORD lpdwDataSize) {
        if (!lpdwDataSize) return DPERR_INVALIDPARAMS;
        if (!lpData || *lpdwDataSize < sizeof(DPNAME)) {
            *lpdwDataSize = sizeof(DPNAME);
            return DPERR_BUFFERTOOSMALL;
        }
        const char* foundName = "Player";
        for (int i = 0; i < g_playerCount; ++i) {
            if (g_players[i].id == idPlayer) {
                foundName = g_players[i].name;
                break;
            }
        }
        DPNAME* name = (DPNAME*)lpData;
        memset(name, 0, sizeof(DPNAME));
        name->dwSize = sizeof(DPNAME);
        name->lpszShortNameA = const_cast<char*>(foundName);
        name->lpszLongNameA = const_cast<char*>(foundName);
        *lpdwDataSize = sizeof(DPNAME);
        return DP_OK;
    }
    HRESULT STDMETHODCALLTYPE GetSessionDesc(LPVOID lpData, LPDWORD lpdwDataSize) {
        if (!lpdwDataSize) return DPERR_INVALIDPARAMS;
        if (*lpdwDataSize < sizeof(DPSESSIONDESC2)) { *lpdwDataSize = sizeof(DPSESSIONDESC2); return DPERR_BUFFERTOOSMALL; }
        DPSESSIONDESC2* desc = (DPSESSIONDESC2*)lpData;
        memset(desc, 0, sizeof(*desc));
        desc->dwSize = sizeof(*desc);
        desc->dwMaxPlayers = 8;
        desc->dwCurrentPlayers = (DWORD)(g_playerCount > 0 ? g_playerCount : 1);
        desc->guidInstance = makeRoomGuid(g_currentRoomId);
        desc->lpszSessionNameA = (g_currentRoomName[0] != '\0') ? g_currentRoomName : const_cast<char*>("RoR Game");
        DP_LOG("[DP] GetSessionDesc room='%s' name='%s' players=%u",
               g_currentRoomId, desc->lpszSessionNameA, (unsigned)desc->dwCurrentPlayers);
        return DP_OK;
    }
    HRESULT STDMETHODCALLTYPE Initialize(LPGUID) {
        ws_ror_connect();
        return DP_OK;
    }
    HRESULT STDMETHODCALLTYPE Open(LPDPSESSIONDESC2 lpsd, DWORD dwFlags) {
        ws_ror_connect();
        char buf[512];
        if (dwFlags & DPOPEN_CREATE) {
            g_isCreatingHost = true;
            g_playerCount = 0;
            g_inSession = false;
            g_myPlayerId = 0;
            g_localPlayerId = 0;
            g_hostPlayerId = 0;
            resetRxQueue();
            const char* rname = (lpsd && lpsd->lpszSessionNameA && lpsd->lpszSessionNameA[0]) ? lpsd->lpszSessionNameA : "RoR Game";
            copyStr(g_currentRoomName, sizeof(g_currentRoomName), rname);
            int maxP = (lpsd && lpsd->dwMaxPlayers >= 2) ? (int)lpsd->dwMaxPlayers : 8;
            snprintf(buf, sizeof(buf), "{\"t\":\"ror_create\",\"roomName\":\"%s\",\"playerName\":\"Host\",\"maxPlayers\":%d}", rname, maxP);
            DP_LOG("[DP] Open CREATE: %s", buf);
            ws_ror_send_json(buf);
            return DP_OK;
        }
        if (dwFlags & DPOPEN_JOIN) {
            g_isCreatingHost = false;
            g_playerCount = 0;
            g_inSession = false;
            g_myPlayerId = 0;
            g_localPlayerId = 0;
            g_hostPlayerId = 0;
            resetRxQueue();
            char rid[32];
            rid[0] = '\0';
            if (lpsd) guidToRoomId(lpsd->guidInstance, rid, sizeof(rid));
            if (rid[0] == '\0' && g_roomCount > 0) copyStr(rid, sizeof(rid), g_rooms[0].id);
            copyStr(g_currentRoomId, sizeof(g_currentRoomId), rid);
            snprintf(buf, sizeof(buf), "{\"t\":\"ror_join\",\"roomId\":\"%s\",\"playerName\":\"Player\"}", rid);
            DP_LOG("[DP] Open JOIN: %s", buf);
            ws_ror_send_json(buf);
            return DP_OK;
        }
        return DP_OK;
    }
    HRESULT STDMETHODCALLTYPE Receive(LPDPID lpidFrom, LPDPID lpidTo, DWORD dwFlags, LPVOID lpData, LPDWORD lpdwDataSize) {
        if (g_rxCount <= 0) return DPERR_NOMESSAGES;
        WsPacket& pkt = g_rxQueue[g_rxHead];
        if (lpidFrom) *lpidFrom = pkt.fromId;
        if (lpidTo) *lpidTo = pkt.toId;

        if ((dwFlags & DPRECEIVE_PEEK) != 0) {
            if (lpdwDataSize) {
                DWORD bufSize = *lpdwDataSize;
                *lpdwDataSize = (DWORD)pkt.len;
                if (lpData && bufSize < (DWORD)pkt.len) {
                    return DPERR_BUFFERTOOSMALL;
                }
                if (lpData && pkt.len > 0) {
                    memcpy(lpData, pkt.data, pkt.len);
                }
            }
            return DP_OK;
        }

        if (!lpData || (lpdwDataSize && *lpdwDataSize < (DWORD)pkt.len)) {
            if (lpdwDataSize) *lpdwDataSize = (DWORD)pkt.len;
            return DPERR_BUFFERTOOSMALL;
        }
        if (pkt.len > 0) memcpy(lpData, pkt.data, pkt.len);
        if (lpdwDataSize) *lpdwDataSize = (DWORD)pkt.len;
        DP_LOG("[DP] Receive from=%u to=%u len=%d",
               (unsigned)pkt.fromId, (unsigned)pkt.toId, pkt.len);
        g_rxHead = (g_rxHead + 1) % MAX_WS_PACKETS;
        --g_rxCount;
        return DP_OK;
    }
    HRESULT STDMETHODCALLTYPE Send(DPID, DPID idTo, DWORD, LPVOID lpData, DWORD dwDataSize) {
        uint32_t dest = 0;
        if (idTo != DPID_ALLPLAYERS && idTo != 0) dest = (uint32_t)idTo;
        if (g_dpLog) {
            if (dwDataSize > 0 && lpData) {
                const uint8_t* b = (const uint8_t*)lpData;
                char hex[64] = "";
                int n = dwDataSize < 16 ? (int)dwDataSize : 16;
                for (int i = 0; i < n; ++i) snprintf(hex + i * 3, sizeof(hex) - i * 3, "%02X ", b[i]);
                emscripten_log(EM_LOG_WARN, "[DP] Send idTo=%u dest=%u size=%u data=%s",
                               (unsigned)idTo, (unsigned)dest, (unsigned)dwDataSize, hex);
            } else {
                emscripten_log(EM_LOG_WARN, "[DP] Send idTo=%u dest=%u size=%u",
                               (unsigned)idTo, (unsigned)dest, (unsigned)dwDataSize);
            }
        }
        ws_ror_send_binary(dest, (const uint8_t*)lpData, (uint32_t)dwDataSize);
        return DP_OK;
    }

    HRESULT STDMETHODCALLTYPE SetGroupData(DPID, LPVOID, DWORD, DWORD) { return DP_OK; }
    HRESULT STDMETHODCALLTYPE SetGroupName(DPID, LPDPNAME, DWORD) { return DP_OK; }
    HRESULT STDMETHODCALLTYPE SetPlayerData(DPID idPlayer, LPVOID lpData, DWORD dwDataSize, DWORD) {
        DP_LOG("[DP] SetPlayerData id=%u size=%u", (unsigned)idPlayer, (unsigned)dwDataSize);
        if (!lpData || dwDataSize == 0) return DP_OK;
        uint8_t buf[4100];
        if (dwDataSize > 4096) dwDataSize = 4096;
        buf[0] = 0xFE; buf[1] = 0xED; buf[2] = 0xDA; buf[3] = 0x7A;
        memcpy(buf + 4, lpData, dwDataSize);
        ws_ror_send_binary(0, buf, dwDataSize + 4);
        return DP_OK;
    }
    HRESULT STDMETHODCALLTYPE SetPlayerName(DPID, LPDPNAME, DWORD) { return DP_OK; }
    HRESULT STDMETHODCALLTYPE SetSessionDesc(LPDPSESSIONDESC2, DWORD) { return DP_OK; }

    // IDirectPlay3 methods
    HRESULT STDMETHODCALLTYPE AddGroupToGroup(DPID, DPID) { return DP_OK; }
    HRESULT STDMETHODCALLTYPE CreateGroupInGroup(DPID, LPDPID, LPDPNAME, LPVOID, DWORD, DWORD) { return DP_OK; }
    HRESULT STDMETHODCALLTYPE DeleteGroupFromGroup(DPID, DPID) { return DP_OK; }
    HRESULT STDMETHODCALLTYPE EnumConnections(LPCGUID, LPDPENUMCONNECTIONSCALLBACK lpEnumCallback, LPVOID lpContext, DWORD) {
        if (!lpEnumCallback) return DPERR_INVALIDPARAMS;
        DPNAME name;
        memset(&name, 0, sizeof(name));
        name.dwSize = sizeof(name);
        name.lpszShortNameA = const_cast<char*>("Node.js WebSocket Server (Render)");
        lpEnumCallback(&kWsProviderGuid, 0, 0, &name, 0, lpContext);
        return DP_OK;
    }
    HRESULT STDMETHODCALLTYPE EnumGroupsInGroup(DPID, LPGUID, LPDPENUMPLAYERSCALLBACK2, LPVOID, DWORD) { return DP_OK; }
    HRESULT STDMETHODCALLTYPE GetGroupConnectionSettings(DWORD, DPID, LPVOID, LPDWORD) { return DP_OK; }
    HRESULT STDMETHODCALLTYPE InitializeConnection(LPVOID, DWORD) {
        ws_ror_connect();
        return DP_OK;
    }
    HRESULT STDMETHODCALLTYPE SecureOpen(LPCDPSESSIONDESC2, DWORD, LPCDPSECURITYDESC, LPCDPCREDENTIALS) { return DP_OK; }
    HRESULT STDMETHODCALLTYPE SendChatMessage(DPID, DPID, DWORD, LPDPCHAT) { return DP_OK; }
    HRESULT STDMETHODCALLTYPE SetGroupConnectionSettings(DWORD, DPID, LPDPLCONNECTION) { return DP_OK; }
    HRESULT STDMETHODCALLTYPE StartSession(DWORD, DPID) { return DP_OK; }
    HRESULT STDMETHODCALLTYPE GetGroupFlags(DPID, LPDWORD) { return DP_OK; }
    HRESULT STDMETHODCALLTYPE GetGroupParent(DPID, LPDPID) { return DP_OK; }
    HRESULT STDMETHODCALLTYPE GetPlayerAccount(DPID, DWORD, LPVOID, LPDWORD) { return DP_OK; }
    HRESULT STDMETHODCALLTYPE GetPlayerFlags(DPID, LPDWORD) { return DP_OK; }
    HRESULT STDMETHODCALLTYPE GetPlayerOwner(DPID, LPDPID) { return DP_OK; }
    HRESULT STDMETHODCALLTYPE GetGroupOwner(DPID, LPDPID) { return DP_OK; }
    HRESULT STDMETHODCALLTYPE SetGroupOwner(DPID, DPID) { return DP_OK; }
    HRESULT STDMETHODCALLTYPE SetPlayerOwner(DPID, DPID) { return DP_OK; }
    HRESULT STDMETHODCALLTYPE SendEx(DPID from, DPID to, DWORD flags, LPVOID data, DWORD size, DWORD, DWORD, LPVOID, LPDWORD) {
        return Send(from, to, flags, data, size);
    }
    HRESULT STDMETHODCALLTYPE GetMessageQueue(DPID, DPID, DWORD, LPDWORD lpdwNumMsgs, LPDWORD) {
        return GetMessageCount(0, lpdwNumMsgs);
    }
    HRESULT STDMETHODCALLTYPE CancelMessage(DWORD, DWORD) { return DP_OK; }
    HRESULT STDMETHODCALLTYPE CancelPriority(DWORD, DWORD, DWORD) { return DP_OK; }

private:
    ULONG refCount_;
};

extern "C" IDirectPlay3* CreateWebSocketDirectPlay3() {
    return new FakeDirectPlay3();
}
