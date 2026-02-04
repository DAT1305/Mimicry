// =====================================================
// CALLBACK INTERCEPTION FOR STEAM LOBBY JOIN
// (Must be before extern "C" block)
// =====================================================

// Forward declaration - defined later in DllMain section
static HMODULE g_hThisDll;

// Callback IDs
#define k_iGameLobbyJoinRequested 333
#define k_iLobbyEnter 504
#define k_iGameRichPresenceJoinRequested 337

// GameLobbyJoinRequested_t structure
#pragma pack(push, 8)
struct GameLobbyJoinRequested_t {
    unsigned long long m_steamIDLobby;
    unsigned long long m_steamIDFriend;
};
#pragma pack(pop)

// GameRichPresenceJoinRequested_t structure
#pragma pack(push, 8)
struct GameRichPresenceJoinRequested_t {
    unsigned long long m_steamIDFriend;
    char m_rgchConnect[256];
};
#pragma pack(pop)

// CallbackMsg_t for manual dispatch
#pragma pack(push, 8)
struct CallbackMsg_t {
    int m_hSteamUser;
    int m_iCallback;
    unsigned char* m_pubParam;
    int m_cubParam;
};
#pragma pack(pop)

// CCallbackBase structure for registering callbacks
#pragma pack(push, 8)
struct CCallbackBase {
    unsigned char m_nCallbackFlags;
    int m_iCallback;
};
#pragma pack(pop)

#define k_ECallbackFlagsRegistered 0x01

// File path for callback data (relative to DLL location)
static char g_CallbackFilePath[MAX_PATH] = {0};
static bool g_CallbackFilePathInit = false;

static void InitCallbackFilePath() {
    if (g_CallbackFilePathInit) return;
    
    char dllPath[MAX_PATH];
    if (GetModuleFileNameA(g_hThisDll, dllPath, MAX_PATH)) {
        // Get directory of DLL
        char* lastSlash = strrchr(dllPath, '\\');
        if (lastSlash) {
            *lastSlash = '\0';
            snprintf(g_CallbackFilePath, MAX_PATH, "%s\\steam_lobby_callback.txt", dllPath);
            g_CallbackFilePathInit = true;
            Log("[SpacewarWrapper] Callback file path: %s", g_CallbackFilePath);
        }
    }
}

void WriteJoinRequestCallback(unsigned long long lobbyId, unsigned long long friendId) {
    InitCallbackFilePath();
    if (!g_CallbackFilePathInit) return;
    
    FILE* f = fopen(g_CallbackFilePath, "w");
    if (f) {
        fprintf(f, "%llu\n%llu\n", lobbyId, friendId);
        fclose(f);
        Log("[SpacewarWrapper] Wrote join request: LobbyID=%llu, FriendID=%llu", lobbyId, friendId);
    }
}

// Write rich presence join request (room code from connect string)
void WriteRichPresenceJoinCallback(const char* connectString, unsigned long long friendId) {
    InitCallbackFilePath();
    if (!g_CallbackFilePathInit) return;
    
    // Parse connect string to extract room code
    // Format: +connect_room <roomCode>
    const char* roomCode = connectString;
    if (strncmp(connectString, "+connect_room ", 14) == 0) {
        roomCode = connectString + 14;
    }
    
    // Write to callback file with RICHPRESENCE marker
    FILE* f = fopen(g_CallbackFilePath, "w");
    if (f) {
        fprintf(f, "RICHPRESENCE\n%s\n%llu\n", roomCode, friendId);
        fclose(f);
        Log("[SpacewarWrapper] Wrote rich presence join: RoomCode=%s, FriendID=%llu", roomCode, friendId);
    }
}

// Our callback class for GameLobbyJoinRequested_t
class CGameLobbyJoinRequestedCallback {
public:
    CCallbackBase m_base;
    
    void Run(GameLobbyJoinRequested_t* pParam) {
        Log("[SpacewarWrapper] !!! CGameLobbyJoinRequestedCallback::Run() !!!");
        Log("[SpacewarWrapper] LobbyID: %llu, FriendID: %llu", pParam->m_steamIDLobby, pParam->m_steamIDFriend);
        WriteJoinRequestCallback(pParam->m_steamIDLobby, pParam->m_steamIDFriend);
    }
};

static CGameLobbyJoinRequestedCallback g_LobbyJoinCallback;
static bool g_CallbackRegistered = false;

// Register our callback after Steam init
void RegisterLobbyJoinCallback() {
    if (g_CallbackRegistered) return;
    
    HMODULE real = LoadRealSteamAPI();
    if (!real) return;
    
    typedef void (*RegisterCallbackF)(CCallbackBase*, int);
    RegisterCallbackF registerFunc = (RegisterCallbackF)GetProcAddress(real, "SteamAPI_RegisterCallback");
    
    if (registerFunc) {
        g_LobbyJoinCallback.m_base.m_nCallbackFlags = 0;
        g_LobbyJoinCallback.m_base.m_iCallback = k_iGameLobbyJoinRequested;
        
        registerFunc(&g_LobbyJoinCallback.m_base, k_iGameLobbyJoinRequested);
        g_CallbackRegistered = true;
        Log("[SpacewarWrapper] Registered GameLobbyJoinRequested callback (ID=%d)", k_iGameLobbyJoinRequested);
    } else {
        Log("[SpacewarWrapper] Failed to get SteamAPI_RegisterCallback");
    }
}

// Flag to track if we've initialized manual dispatch
static bool g_ManualDispatchInit = false;
static int g_SteamPipe = 0;

// =====================================================
// BACKGROUND CALLBACK POLLING THREAD
// Since game doesn't call RunCallbacks, we poll ourselves
// =====================================================
static HANDLE g_CallbackThread = NULL;
static bool g_CallbackThreadRunning = false;

static void PollCallbacksOnce() {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return;
    
    // Initialize manual dispatch if not done
    if (!g_ManualDispatchInit) {
        typedef void (*InitF)();
        InitF initFunc = (InitF)GetProcAddress(real, "SteamAPI_ManualDispatch_Init");
        if (initFunc) {
            initFunc();
            g_ManualDispatchInit = true;
            Log("[CallbackThread] Manual dispatch initialized");
        }
    }
    
    // Get steam pipe if not cached
    if (g_SteamPipe == 0) {
        typedef int (*GetPipeF)();
        GetPipeF getPipe = (GetPipeF)GetProcAddress(real, "SteamAPI_GetHSteamPipe");
        if (getPipe) {
            g_SteamPipe = getPipe();
            if (g_SteamPipe != 0) {
                Log("[CallbackThread] Got SteamPipe: %d", g_SteamPipe);
            }
        }
    }
    
    if (g_SteamPipe == 0) return;
    
    // Run frame to process callbacks
    typedef void (*RunFrameF)(int);
    RunFrameF runFrame = (RunFrameF)GetProcAddress(real, "SteamAPI_ManualDispatch_RunFrame");
    if (runFrame) {
        runFrame(g_SteamPipe);
    }
    
    // Get callbacks and intercept GameLobbyJoinRequested_t
    typedef bool (*GetNextF)(int, CallbackMsg_t*);
    typedef void (*FreeLastF)(int);
    GetNextF getNext = (GetNextF)GetProcAddress(real, "SteamAPI_ManualDispatch_GetNextCallback");
    FreeLastF freeLast = (FreeLastF)GetProcAddress(real, "SteamAPI_ManualDispatch_FreeLastCallback");
    
    if (getNext && freeLast) {
        CallbackMsg_t callback;
        while (getNext(g_SteamPipe, &callback)) {
            // Log ALL callbacks for debugging
            Log("[CallbackThread] Callback received: ID=%d, size=%d", callback.m_iCallback, callback.m_cubParam);
            
            // Check for GameLobbyJoinRequested_t
            if (callback.m_iCallback == k_iGameLobbyJoinRequested) {
                if (callback.m_pubParam && callback.m_cubParam >= (int)sizeof(GameLobbyJoinRequested_t)) {
                    GameLobbyJoinRequested_t* joinReq = (GameLobbyJoinRequested_t*)callback.m_pubParam;
                    Log("[CallbackThread] !!! GameLobbyJoinRequested_t received !!!");
                    Log("[CallbackThread] LobbyID: %llu, FriendID: %llu", joinReq->m_steamIDLobby, joinReq->m_steamIDFriend);
                    
                    // Write to file for plugin to read
                    WriteJoinRequestCallback(joinReq->m_steamIDLobby, joinReq->m_steamIDFriend);
                }
            }
            // Check for GameRichPresenceJoinRequested_t
            else if (callback.m_iCallback == k_iGameRichPresenceJoinRequested) {
                if (callback.m_pubParam && callback.m_cubParam >= (int)sizeof(GameRichPresenceJoinRequested_t)) {
                    GameRichPresenceJoinRequested_t* joinReq = (GameRichPresenceJoinRequested_t*)callback.m_pubParam;
                    Log("[CallbackThread] !!! GameRichPresenceJoinRequested_t received !!!");
                    Log("[CallbackThread] FriendID: %llu, Connect: %s", joinReq->m_steamIDFriend, joinReq->m_rgchConnect);
                    
                    // Write to file for plugin to read
                    WriteRichPresenceJoinCallback(joinReq->m_rgchConnect, joinReq->m_steamIDFriend);
                }
            }
            // Log other interesting callbacks (first time only)
            else if (callback.m_iCallback == k_iLobbyEnter) {
                Log("[CallbackThread] LobbyEnter callback received");
            }
            
            freeLast(g_SteamPipe);
        }
    }
}

static DWORD WINAPI CallbackPollingThread(LPVOID lpParam) {
    Log("[CallbackThread] Started - polling every 100ms");
    
    // Wait a bit for Steam to fully initialize
    Sleep(2000);
    
    int pollCount = 0;
    while (g_CallbackThreadRunning) {
        PollCallbacksOnce();
        pollCount++;
        
        // Log every 100 polls (10 seconds)
        if (pollCount % 100 == 0) {
            Log("[CallbackThread] Still running... (polls=%d, pipe=%d)", pollCount, g_SteamPipe);
        }
        
        Sleep(100); // Poll every 100ms
    }
    
    Log("[CallbackThread] Stopped");
    return 0;
}

void StartCallbackPollingThread() {
    if (g_CallbackThread != NULL) return;
    
    g_CallbackThreadRunning = true;
    g_CallbackThread = CreateThread(NULL, 0, CallbackPollingThread, NULL, 0, NULL);
    if (g_CallbackThread) {
        Log("[SpacewarWrapper] Callback polling thread started");
    } else {
        Log("[SpacewarWrapper] Failed to start callback polling thread");
    }
}

static void StopCallbackPollingThread() {
    if (g_CallbackThread == NULL) return;
    
    g_CallbackThreadRunning = false;
    WaitForSingleObject(g_CallbackThread, 2000);
    CloseHandle(g_CallbackThread);
    g_CallbackThread = NULL;
    Log("[SpacewarWrapper] Callback polling thread stopped");
}

// =====================================================
// CRITICAL ACCESSOR FUNCTIONS
// These are called directly by games, not through interfaces
// =====================================================

extern "C" {

// HSteamUser/HSteamPipe accessors
__attribute__((dllexport)) int SteamAPI_GetHSteamUser() {
    Log("[SpacewarWrapper] GetHSteamUser()");
    HMODULE real = LoadRealSteamAPI();
    if (!real) return 0;
    typedef int (*F)();
    F f = (F)GetProcAddress(real, "SteamAPI_GetHSteamUser");
    if (f) {
        int res = f();
        Log("[SpacewarWrapper] GetHSteamUser() -> %d", res);
        return res;
    }
    return 0;
}

__attribute__((dllexport)) int SteamAPI_GetHSteamPipe() {
    Log("[SpacewarWrapper] GetHSteamPipe()");
    HMODULE real = LoadRealSteamAPI();
    if (!real) return 0;
    typedef int (*F)();
    F f = (F)GetProcAddress(real, "SteamAPI_GetHSteamPipe");
    if (f) {
        int res = f();
        Log("[SpacewarWrapper] GetHSteamPipe() -> %d", res);
        return res;
    }
    return 0;
}

__attribute__((dllexport)) int GetHSteamUser() {
    return SteamAPI_GetHSteamUser();
}

__attribute__((dllexport)) int GetHSteamPipe() {
    return SteamAPI_GetHSteamPipe();
}

// Callbacks - INTERCEPT GameLobbyJoinRequested_t (333)
static int g_RunCallbacksCount = 0;

__attribute__((dllexport)) void SteamAPI_RunCallbacks() {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return;
    
    // Log first few calls
    g_RunCallbacksCount++;
    if (g_RunCallbacksCount <= 5 || g_RunCallbacksCount % 1000 == 0) {
        Log("[SpacewarWrapper] SteamAPI_RunCallbacks() called (count=%d)", g_RunCallbacksCount);
    }
    
    // Initialize manual dispatch if not done
    if (!g_ManualDispatchInit) {
        typedef void (*InitF)();
        InitF initFunc = (InitF)GetProcAddress(real, "SteamAPI_ManualDispatch_Init");
        if (initFunc) {
            initFunc();
            g_ManualDispatchInit = true;
            Log("[SpacewarWrapper] Manual dispatch initialized for callback interception");
        }
    }
    
    // Get steam pipe if not cached
    if (g_SteamPipe == 0) {
        typedef int (*GetPipeF)();
        GetPipeF getPipe = (GetPipeF)GetProcAddress(real, "SteamAPI_GetHSteamPipe");
        if (getPipe) {
            g_SteamPipe = getPipe();
        }
    }
    
    // Run frame to process callbacks
    typedef void (*RunFrameF)(int);
    RunFrameF runFrame = (RunFrameF)GetProcAddress(real, "SteamAPI_ManualDispatch_RunFrame");
    if (runFrame && g_SteamPipe != 0) {
        runFrame(g_SteamPipe);
    }
    
    // Get callbacks and intercept GameLobbyJoinRequested_t
    typedef bool (*GetNextF)(int, CallbackMsg_t*);
    typedef void (*FreeLastF)(int);
    GetNextF getNext = (GetNextF)GetProcAddress(real, "SteamAPI_ManualDispatch_GetNextCallback");
    FreeLastF freeLast = (FreeLastF)GetProcAddress(real, "SteamAPI_ManualDispatch_FreeLastCallback");
    
    if (getNext && freeLast && g_SteamPipe != 0) {
        CallbackMsg_t callback;
        while (getNext(g_SteamPipe, &callback)) {
            // Check for GameLobbyJoinRequested_t
            if (callback.m_iCallback == k_iGameLobbyJoinRequested) {
                if (callback.m_pubParam && callback.m_cubParam >= sizeof(GameLobbyJoinRequested_t)) {
                    GameLobbyJoinRequested_t* joinReq = (GameLobbyJoinRequested_t*)callback.m_pubParam;
                    Log("[SpacewarWrapper] !!! GameLobbyJoinRequested_t received !!!");
                    Log("[SpacewarWrapper] LobbyID: %llu, FriendID: %llu", joinReq->m_steamIDLobby, joinReq->m_steamIDFriend);
                    
                    // Write to file for plugin to read
                    WriteJoinRequestCallback(joinReq->m_steamIDLobby, joinReq->m_steamIDFriend);
                }
            }
            // Log other interesting callbacks
            else if (callback.m_iCallback == k_iLobbyEnter) {
                Log("[SpacewarWrapper] LobbyEnter callback received");
            }
            
            freeLast(g_SteamPipe);
        }
    }
    
    // Also call original RunCallbacks for any other processing
    typedef void (*F)();
    F f = (F)GetProcAddress(real, "SteamAPI_RunCallbacks");
    if (f) f();
}

// =====================================================
// MANUAL DISPATCH FUNCTIONS (Critical for REPO game)
// =====================================================

static int g_ManualDispatchRunFrameCount = 0;

__attribute__((dllexport)) void SteamAPI_ManualDispatch_Init() {
    Log("[SpacewarWrapper] SteamAPI_ManualDispatch_Init()");
    HMODULE real = LoadRealSteamAPI();
    if (!real) return;
    typedef void (*F)();
    F f = (F)GetProcAddress(real, "SteamAPI_ManualDispatch_Init");
    if (f) f();
}

__attribute__((dllexport)) void SteamAPI_ManualDispatch_RunFrame(int hSteamPipe) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return;
    
    g_ManualDispatchRunFrameCount++;
    if (g_ManualDispatchRunFrameCount <= 5 || g_ManualDispatchRunFrameCount % 1000 == 0) {
        Log("[SpacewarWrapper] SteamAPI_ManualDispatch_RunFrame(pipe=%d) count=%d", hSteamPipe, g_ManualDispatchRunFrameCount);
    }
    
    typedef void (*F)(int);
    F f = (F)GetProcAddress(real, "SteamAPI_ManualDispatch_RunFrame");
    if (f) f(hSteamPipe);
}

__attribute__((dllexport)) bool SteamAPI_ManualDispatch_GetNextCallback(int hSteamPipe, void* pCallbackMsg) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return false;
    typedef bool (*F)(int, void*);
    F f = (F)GetProcAddress(real, "SteamAPI_ManualDispatch_GetNextCallback");
    bool result = f ? f(hSteamPipe, pCallbackMsg) : false;
    
    // Log and intercept callbacks
    if (result && pCallbackMsg) {
        CallbackMsg_t* cb = (CallbackMsg_t*)pCallbackMsg;
        Log("[SpacewarWrapper] GetNextCallback: iCallback=%d", cb->m_iCallback);
        
        // Intercept GameLobbyJoinRequested_t
        if (cb->m_iCallback == k_iGameLobbyJoinRequested && cb->m_pubParam) {
            GameLobbyJoinRequested_t* joinReq = (GameLobbyJoinRequested_t*)cb->m_pubParam;
            Log("[SpacewarWrapper] !!! GameLobbyJoinRequested_t !!!");
            Log("[SpacewarWrapper] LobbyID: %llu, FriendID: %llu", joinReq->m_steamIDLobby, joinReq->m_steamIDFriend);
            WriteJoinRequestCallback(joinReq->m_steamIDLobby, joinReq->m_steamIDFriend);
        }
    }
    
    return result;
}

__attribute__((dllexport)) void SteamAPI_ManualDispatch_FreeLastCallback(int hSteamPipe) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return;
    typedef void (*F)(int);
    F f = (F)GetProcAddress(real, "SteamAPI_ManualDispatch_FreeLastCallback");
    if (f) f(hSteamPipe);
}

__attribute__((dllexport)) bool SteamAPI_ManualDispatch_GetAPICallResult(int hSteamPipe, unsigned long long hSteamAPICall, void* pCallback, int cubCallback, int iCallbackExpected, bool* pbFailed) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return false;
    typedef bool (*F)(int, unsigned long long, void*, int, int, bool*);
    F f = (F)GetProcAddress(real, "SteamAPI_ManualDispatch_GetAPICallResult");
    if (f) return f(hSteamPipe, hSteamAPICall, pCallback, cubCallback, iCallbackExpected, pbFailed);
    return false;
}

__attribute__((dllexport)) void SteamAPI_RegisterCallback(void* pCallback, int iCallback) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return;
    typedef void (*F)(void*, int);
    F f = (F)GetProcAddress(real, "SteamAPI_RegisterCallback");
    if (f) f(pCallback, iCallback);
}

__attribute__((dllexport)) void SteamAPI_UnregisterCallback(void* pCallback) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return;
    typedef void (*F)(void*);
    F f = (F)GetProcAddress(real, "SteamAPI_UnregisterCallback");
    if (f) f(pCallback);
}

__attribute__((dllexport)) void SteamAPI_RegisterCallResult(void* pCallback, unsigned long long hAPICall) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return;
    typedef void (*F)(void*, unsigned long long);
    F f = (F)GetProcAddress(real, "SteamAPI_RegisterCallResult");
    if (f) f(pCallback, hAPICall);
}

__attribute__((dllexport)) void SteamAPI_UnregisterCallResult(void* pCallback, unsigned long long hAPICall) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return;
    typedef void (*F)(void*, unsigned long long);
    F f = (F)GetProcAddress(real, "SteamAPI_UnregisterCallResult");
    if (f) f(pCallback, hAPICall);
}

// Shutdown
__attribute__((dllexport)) void SteamAPI_Shutdown() {
    Log("[SpacewarWrapper] SteamAPI_Shutdown()");
    HMODULE real = LoadRealSteamAPI();
    if (!real) return;
    typedef void (*F)();
    F f = (F)GetProcAddress(real, "SteamAPI_Shutdown");
    if (f) f();
}

// IsSteamRunning
__attribute__((dllexport)) bool SteamAPI_IsSteamRunning() {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return false;
    typedef bool (*F)();
    F f = (F)GetProcAddress(real, "SteamAPI_IsSteamRunning");
    if (f) return f();
    return true;
}

// SteamInternal functions
__attribute__((dllexport)) void* SteamInternal_CreateInterface(const char* version) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return nullptr;
    typedef void* (*F)(const char*);
    F f = (F)GetProcAddress(real, "SteamInternal_CreateInterface");
    if (f) {
        void* res = f(version);
        Log("[SpacewarWrapper] SteamInternal_CreateInterface(%s) -> %p", version, res);
        if (res) ApplyInterfaceHooks(res, version);
        return res;
    }
    return nullptr;
}

__attribute__((dllexport)) void* SteamInternal_ContextInit(void* pContextInitData) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return nullptr;
    typedef void* (*F)(void*);
    F f = (F)GetProcAddress(real, "SteamInternal_ContextInit");
    if (f) return f(pContextInitData);
    return nullptr;
}

__attribute__((dllexport)) void* SteamInternal_FindOrCreateUserInterface(int hSteamUser, const char* pszVersion) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return nullptr;
    typedef void* (*F)(int, const char*);
    F f = (F)GetProcAddress(real, "SteamInternal_FindOrCreateUserInterface");
    if (f) return f(hSteamUser, pszVersion);
    return nullptr;
}

__attribute__((dllexport)) void* SteamInternal_FindOrCreateGameServerInterface(int hSteamUser, const char* pszVersion) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return nullptr;
    typedef void* (*F)(int, const char*);
    F f = (F)GetProcAddress(real, "SteamInternal_FindOrCreateGameServerInterface");
    if (f) return f(hSteamUser, pszVersion);
    return nullptr;
}


// =====================================================
// VERSIONED ACCESSOR FUNCTIONS (SteamAPI_SteamXxx_vXXX)
// These return interface pointers for specific versions
// =====================================================

__attribute__((dllexport)) void* SteamAPI_SteamApps_v008() {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return nullptr;
    typedef void* (*F)();
    F f = (F)GetProcAddress(real, "SteamAPI_SteamApps_v008");
    void* result = f ? f() : nullptr;
    Log("[SpacewarWrapper] SteamAPI_SteamApps_v008() -> %p", result);
    if (result) ApplyInterfaceHooks(result, "STEAMAPPS");
    return result;
}

__attribute__((dllexport)) void* SteamAPI_SteamUser_v023() {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return nullptr;
    typedef void* (*F)();
    F f = (F)GetProcAddress(real, "SteamAPI_SteamUser_v023");
    return f ? f() : nullptr;
}

__attribute__((dllexport)) void* SteamAPI_SteamFriends_v017() {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return nullptr;
    typedef void* (*F)();
    F f = (F)GetProcAddress(real, "SteamAPI_SteamFriends_v017");
    return f ? f() : nullptr;
}

__attribute__((dllexport)) void* SteamAPI_SteamUtils_v010() {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return nullptr;
    typedef void* (*F)();
    F f = (F)GetProcAddress(real, "SteamAPI_SteamUtils_v010");
    return f ? f() : nullptr;
}

__attribute__((dllexport)) void* SteamAPI_SteamMatchmaking_v009() {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return nullptr;
    typedef void* (*F)();
    F f = (F)GetProcAddress(real, "SteamAPI_SteamMatchmaking_v009");
    return f ? f() : nullptr;
}

__attribute__((dllexport)) void* SteamAPI_SteamMatchmakingServers_v002() {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return nullptr;
    typedef void* (*F)();
    F f = (F)GetProcAddress(real, "SteamAPI_SteamMatchmakingServers_v002");
    return f ? f() : nullptr;
}

__attribute__((dllexport)) void* SteamAPI_SteamUserStats_v013() {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return nullptr;
    typedef void* (*F)();
    F f = (F)GetProcAddress(real, "SteamAPI_SteamUserStats_v013");
    return f ? f() : nullptr;
}

__attribute__((dllexport)) void* SteamAPI_SteamNetworking_v006() {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return nullptr;
    typedef void* (*F)();
    F f = (F)GetProcAddress(real, "SteamAPI_SteamNetworking_v006");
    return f ? f() : nullptr;
}

__attribute__((dllexport)) void* SteamAPI_SteamRemoteStorage_v016() {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return nullptr;
    typedef void* (*F)();
    F f = (F)GetProcAddress(real, "SteamAPI_SteamRemoteStorage_v016");
    return f ? f() : nullptr;
}

__attribute__((dllexport)) void* SteamAPI_SteamScreenshots_v003() {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return nullptr;
    typedef void* (*F)();
    F f = (F)GetProcAddress(real, "SteamAPI_SteamScreenshots_v003");
    return f ? f() : nullptr;
}

__attribute__((dllexport)) void* SteamAPI_SteamInput_v006() {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return nullptr;
    typedef void* (*F)();
    F f = (F)GetProcAddress(real, "SteamAPI_SteamInput_v006");
    return f ? f() : nullptr;
}

// Additional SteamInput versions for compatibility
__attribute__((dllexport)) void* SteamAPI_SteamInput_v001() {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return nullptr;
    typedef void* (*F)();
    F f = (F)GetProcAddress(real, "SteamAPI_SteamInput_v001");
    if (!f) f = (F)GetProcAddress(real, "SteamAPI_SteamInput_v006"); // Fallback
    return f ? f() : nullptr;
}

__attribute__((dllexport)) void* SteamAPI_SteamInput_v001A() {
    return SteamAPI_SteamInput_v001();
}

__attribute__((dllexport)) void* SteamAPI_SteamInput_v002() {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return nullptr;
    typedef void* (*F)();
    F f = (F)GetProcAddress(real, "SteamAPI_SteamInput_v002");
    if (!f) f = (F)GetProcAddress(real, "SteamAPI_SteamInput_v006");
    return f ? f() : nullptr;
}

__attribute__((dllexport)) void* SteamAPI_SteamInput_v003() {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return nullptr;
    typedef void* (*F)();
    F f = (F)GetProcAddress(real, "SteamAPI_SteamInput_v003");
    if (!f) f = (F)GetProcAddress(real, "SteamAPI_SteamInput_v006");
    return f ? f() : nullptr;
}

__attribute__((dllexport)) void* SteamAPI_SteamInput_v004() {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return nullptr;
    typedef void* (*F)();
    F f = (F)GetProcAddress(real, "SteamAPI_SteamInput_v004");
    if (!f) f = (F)GetProcAddress(real, "SteamAPI_SteamInput_v006");
    return f ? f() : nullptr;
}

__attribute__((dllexport)) void* SteamAPI_SteamInput_v005() {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return nullptr;
    typedef void* (*F)();
    F f = (F)GetProcAddress(real, "SteamAPI_SteamInput_v005");
    if (!f) f = (F)GetProcAddress(real, "SteamAPI_SteamInput_v006");
    return f ? f() : nullptr;
}

__attribute__((dllexport)) void* SteamAPI_SteamInput_v006A() {
    return SteamAPI_SteamInput_v006();
}

__attribute__((dllexport)) void* SteamAPI_SteamUGC_v020() {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return nullptr;
    typedef void* (*F)();
    F f = (F)GetProcAddress(real, "SteamAPI_SteamUGC_v020");
    return f ? f() : nullptr;
}

__attribute__((dllexport)) void* SteamAPI_SteamMusic_v001() {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return nullptr;
    typedef void* (*F)();
    F f = (F)GetProcAddress(real, "SteamAPI_SteamMusic_v001");
    return f ? f() : nullptr;
}

__attribute__((dllexport)) void* SteamAPI_SteamInventory_v003() {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return nullptr;
    typedef void* (*F)();
    F f = (F)GetProcAddress(real, "SteamAPI_SteamInventory_v003");
    return f ? f() : nullptr;
}

__attribute__((dllexport)) void* SteamAPI_SteamParentalSettings_v001() {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return nullptr;
    typedef void* (*F)();
    F f = (F)GetProcAddress(real, "SteamAPI_SteamParentalSettings_v001");
    return f ? f() : nullptr;
}

__attribute__((dllexport)) void* SteamAPI_SteamParties_v002() {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return nullptr;
    typedef void* (*F)();
    F f = (F)GetProcAddress(real, "SteamAPI_SteamParties_v002");
    return f ? f() : nullptr;
}

__attribute__((dllexport)) void* SteamAPI_SteamNetworkingSockets_SteamAPI_v012() {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return nullptr;
    typedef void* (*F)();
    F f = (F)GetProcAddress(real, "SteamAPI_SteamNetworkingSockets_SteamAPI_v012");
    return f ? f() : nullptr;
}

__attribute__((dllexport)) void* SteamAPI_SteamNetworkingUtils_SteamAPI_v004() {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return nullptr;
    typedef void* (*F)();
    F f = (F)GetProcAddress(real, "SteamAPI_SteamNetworkingUtils_SteamAPI_v004");
    return f ? f() : nullptr;
}

__attribute__((dllexport)) void* SteamAPI_SteamVideo_v007() {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return nullptr;
    typedef void* (*F)();
    F f = (F)GetProcAddress(real, "SteamAPI_SteamVideo_v007");
    return f ? f() : nullptr;
}

__attribute__((dllexport)) void* SteamAPI_SteamVideo_v007A() {
    return SteamAPI_SteamVideo_v007();
}

// =====================================================
// OLD STYLE ACCESSORS (SteamXxx() functions)
// =====================================================

__attribute__((dllexport)) void* SteamClient() {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return nullptr;
    typedef void* (*F)();
    F f = (F)GetProcAddress(real, "SteamClient");
    return f ? f() : nullptr;
}

__attribute__((dllexport)) void* SteamUser() {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return nullptr;
    typedef void* (*F)();
    F f = (F)GetProcAddress(real, "SteamUser");
    return f ? f() : nullptr;
}

__attribute__((dllexport)) void* SteamFriends() {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return nullptr;
    typedef void* (*F)();
    F f = (F)GetProcAddress(real, "SteamFriends");
    return f ? f() : nullptr;
}

__attribute__((dllexport)) void* SteamUtils() {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return nullptr;
    typedef void* (*F)();
    F f = (F)GetProcAddress(real, "SteamUtils");
    return f ? f() : nullptr;
}

__attribute__((dllexport)) void* SteamMatchmaking() {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return nullptr;
    typedef void* (*F)();
    F f = (F)GetProcAddress(real, "SteamMatchmaking");
    return f ? f() : nullptr;
}

__attribute__((dllexport)) void* SteamUserStats() {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return nullptr;
    typedef void* (*F)();
    F f = (F)GetProcAddress(real, "SteamUserStats");
    return f ? f() : nullptr;
}

__attribute__((dllexport)) void* SteamApps() {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return nullptr;
    typedef void* (*F)();
    F f = (F)GetProcAddress(real, "SteamApps");
    return f ? f() : nullptr;
}

__attribute__((dllexport)) void* SteamNetworking() {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return nullptr;
    typedef void* (*F)();
    F f = (F)GetProcAddress(real, "SteamNetworking");
    return f ? f() : nullptr;
}

__attribute__((dllexport)) void* SteamMatchmakingServers() {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return nullptr;
    typedef void* (*F)();
    F f = (F)GetProcAddress(real, "SteamMatchmakingServers");
    return f ? f() : nullptr;
}

__attribute__((dllexport)) void* SteamRemoteStorage() {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return nullptr;
    typedef void* (*F)();
    F f = (F)GetProcAddress(real, "SteamRemoteStorage");
    return f ? f() : nullptr;
}

__attribute__((dllexport)) void* SteamScreenshots() {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return nullptr;
    typedef void* (*F)();
    F f = (F)GetProcAddress(real, "SteamScreenshots");
    return f ? f() : nullptr;
}

__attribute__((dllexport)) void* SteamHTTP() {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return nullptr;
    typedef void* (*F)();
    F f = (F)GetProcAddress(real, "SteamHTTP");
    return f ? f() : nullptr;
}

__attribute__((dllexport)) void* SteamController() {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return nullptr;
    typedef void* (*F)();
    F f = (F)GetProcAddress(real, "SteamController");
    return f ? f() : nullptr;
}

__attribute__((dllexport)) void* SteamUGC() {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return nullptr;
    typedef void* (*F)();
    F f = (F)GetProcAddress(real, "SteamUGC");
    return f ? f() : nullptr;
}

__attribute__((dllexport)) void* SteamAppList() {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return nullptr;
    typedef void* (*F)();
    F f = (F)GetProcAddress(real, "SteamAppList");
    return f ? f() : nullptr;
}

__attribute__((dllexport)) void* SteamMusic() {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return nullptr;
    typedef void* (*F)();
    F f = (F)GetProcAddress(real, "SteamMusic");
    return f ? f() : nullptr;
}

__attribute__((dllexport)) void* SteamMusicRemote() {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return nullptr;
    typedef void* (*F)();
    F f = (F)GetProcAddress(real, "SteamMusicRemote");
    return f ? f() : nullptr;
}

__attribute__((dllexport)) void* SteamHTMLSurface() {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return nullptr;
    typedef void* (*F)();
    F f = (F)GetProcAddress(real, "SteamHTMLSurface");
    return f ? f() : nullptr;
}

__attribute__((dllexport)) void* SteamInventory() {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return nullptr;
    typedef void* (*F)();
    F f = (F)GetProcAddress(real, "SteamInventory");
    return f ? f() : nullptr;
}

__attribute__((dllexport)) void* SteamVideo() {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return nullptr;
    typedef void* (*F)();
    F f = (F)GetProcAddress(real, "SteamVideo");
    return f ? f() : nullptr;
}

__attribute__((dllexport)) void* SteamParentalSettings() {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return nullptr;
    typedef void* (*F)();
    F f = (F)GetProcAddress(real, "SteamParentalSettings");
    return f ? f() : nullptr;
}

__attribute__((dllexport)) void* SteamInput() {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return nullptr;
    typedef void* (*F)();
    F f = (F)GetProcAddress(real, "SteamInput");
    return f ? f() : nullptr;
}

__attribute__((dllexport)) void* SteamRemotePlay() {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return nullptr;
    typedef void* (*F)();
    F f = (F)GetProcAddress(real, "SteamRemotePlay");
    return f ? f() : nullptr;
}

__attribute__((dllexport)) void* SteamNetworkingMessages() {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return nullptr;
    typedef void* (*F)();
    F f = (F)GetProcAddress(real, "SteamNetworkingMessages");
    return f ? f() : nullptr;
}

__attribute__((dllexport)) void* SteamNetworkingSockets() {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return nullptr;
    typedef void* (*F)();
    F f = (F)GetProcAddress(real, "SteamNetworkingSockets");
    return f ? f() : nullptr;
}

__attribute__((dllexport)) void* SteamNetworkingUtils() {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return nullptr;
    typedef void* (*F)();
    F f = (F)GetProcAddress(real, "SteamNetworkingUtils");
    return f ? f() : nullptr;
}

__attribute__((dllexport)) void* SteamGameSearch() {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return nullptr;
    typedef void* (*F)();
    F f = (F)GetProcAddress(real, "SteamGameSearch");
    return f ? f() : nullptr;
}

__attribute__((dllexport)) void* SteamParties() {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return nullptr;
    typedef void* (*F)();
    F f = (F)GetProcAddress(real, "SteamParties");
    return f ? f() : nullptr;
}


// =====================================================
// GAME SERVER FUNCTIONS (Required for Outlast, etc.)
// =====================================================

__attribute__((dllexport)) bool SteamGameServer_Init(unsigned int unIP, unsigned short usSteamPort, unsigned short usGamePort, unsigned short usQueryPort, int eServerMode, const char* pchVersionString) {
    Log("[SpacewarWrapper] SteamGameServer_Init(IP=%u, SteamPort=%u, GamePort=%u, QueryPort=%u, Mode=%d, Version=%s)", 
        unIP, usSteamPort, usGamePort, usQueryPort, eServerMode, pchVersionString ? pchVersionString : "NULL");
    HMODULE real = LoadRealSteamAPI();
    if (!real) return false;
    typedef bool (*F)(unsigned int, unsigned short, unsigned short, unsigned short, int, const char*);
    F f = (F)GetProcAddress(real, "SteamGameServer_Init");
    if (f) return f(unIP, usSteamPort, usGamePort, usQueryPort, eServerMode, pchVersionString);
    return false;
}

__attribute__((dllexport)) bool SteamGameServer_InitSafe(unsigned int unIP, unsigned short usSteamPort, unsigned short usGamePort, unsigned short usQueryPort, int eServerMode, const char* pchVersionString) {
    Log("[SpacewarWrapper] SteamGameServer_InitSafe()");
    HMODULE real = LoadRealSteamAPI();
    if (!real) return false;
    typedef bool (*F)(unsigned int, unsigned short, unsigned short, unsigned short, int, const char*);
    F f = (F)GetProcAddress(real, "SteamGameServer_InitSafe");
    if (f) return f(unIP, usSteamPort, usGamePort, usQueryPort, eServerMode, pchVersionString);
    return false;
}

__attribute__((dllexport)) void SteamGameServer_Shutdown() {
    Log("[SpacewarWrapper] SteamGameServer_Shutdown()");
    HMODULE real = LoadRealSteamAPI();
    if (!real) return;
    typedef void (*F)();
    F f = (F)GetProcAddress(real, "SteamGameServer_Shutdown");
    if (f) f();
}

__attribute__((dllexport)) void SteamGameServer_RunCallbacks() {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return;
    typedef void (*F)();
    F f = (F)GetProcAddress(real, "SteamGameServer_RunCallbacks");
    if (f) f();
}

__attribute__((dllexport)) bool SteamGameServer_BSecure() {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return false;
    typedef bool (*F)();
    F f = (F)GetProcAddress(real, "SteamGameServer_BSecure");
    if (f) return f();
    return false;
}

__attribute__((dllexport)) unsigned long long SteamGameServer_GetSteamID() {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return 0;
    typedef unsigned long long (*F)();
    F f = (F)GetProcAddress(real, "SteamGameServer_GetSteamID");
    if (f) return f();
    return 0;
}

__attribute__((dllexport)) int SteamGameServer_GetHSteamPipe() {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return 0;
    typedef int (*F)();
    F f = (F)GetProcAddress(real, "SteamGameServer_GetHSteamPipe");
    if (f) return f();
    return 0;
}

__attribute__((dllexport)) int SteamGameServer_GetHSteamUser() {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return 0;
    typedef int (*F)();
    F f = (F)GetProcAddress(real, "SteamGameServer_GetHSteamUser");
    if (f) return f();
    return 0;
}

__attribute__((dllexport)) void* SteamGameServer() {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return nullptr;
    typedef void* (*F)();
    F f = (F)GetProcAddress(real, "SteamGameServer");
    if (f) return f();
    return nullptr;
}

__attribute__((dllexport)) void* SteamGameServerStats() {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return nullptr;
    typedef void* (*F)();
    F f = (F)GetProcAddress(real, "SteamGameServerStats");
    if (f) return f();
    return nullptr;
}

__attribute__((dllexport)) void* SteamGameServerNetworking() {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return nullptr;
    typedef void* (*F)();
    F f = (F)GetProcAddress(real, "SteamGameServerNetworking");
    if (f) return f();
    return nullptr;
}

__attribute__((dllexport)) void* SteamGameServerUtils() {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return nullptr;
    typedef void* (*F)();
    F f = (F)GetProcAddress(real, "SteamGameServerUtils");
    if (f) return f();
    return nullptr;
}

// =====================================================
// MISC FUNCTIONS
// =====================================================

__attribute__((dllexport)) void SteamAPI_ReleaseCurrentThreadMemory() {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return;
    typedef void (*F)();
    F f = (F)GetProcAddress(real, "SteamAPI_ReleaseCurrentThreadMemory");
    if (f) f();
}

__attribute__((dllexport)) bool SteamAPI_InitSafe() {
    Log("[SpacewarWrapper] SteamAPI_InitSafe()");
    SetupAppID();
    HMODULE real = LoadRealSteamAPI();
    if (!real) return false;
    typedef bool (*F)();
    F f = (F)GetProcAddress(real, "SteamAPI_InitSafe");
    if (f) return f();
    return false;
}

__attribute__((dllexport)) const char* SteamAPI_GetSteamInstallPath() {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return nullptr;
    typedef const char* (*F)();
    F f = (F)GetProcAddress(real, "SteamAPI_GetSteamInstallPath");
    if (f) return f();
    return nullptr;
}

__attribute__((dllexport)) int SteamAPI_InitFlat(void* pOutErrMsg) {
    Log("[SpacewarWrapper] SteamAPI_InitFlat()");
    SetupAppID();
    HMODULE real = LoadRealSteamAPI();
    if (!real) return 1;
    typedef int (*F)(void*);
    F f = (F)GetProcAddress(real, "SteamAPI_InitFlat");
    if (f) return f(pOutErrMsg);
    return 1;
}

// =====================================================
// FLAT API FUNCTIONS NOT IN generated_forwards.cpp
// =====================================================

__attribute__((dllexport)) const char* SteamAPI_ISteamFriends_GetPersonaName(void* self) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return "";
    typedef const char* (*F)(void*);
    F f = (F)GetProcAddress(real, "SteamAPI_ISteamFriends_GetPersonaName");
    if (f) return f(self);
    return "";
}

// =====================================================
// "A" VARIANT ALIASES (Critical for games using flat API)
// These forward to real DLL with the non-A name
// =====================================================

// ISteamUser "A" variants
__attribute__((dllexport)) unsigned int SteamAPI_ISteamUser_GetVoiceOptimalSampleRateA(void* self) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return 0;
    typedef unsigned int (*F)(void*);
    F f = (F)GetProcAddress(real, "SteamAPI_ISteamUser_GetVoiceOptimalSampleRate");
    if (f) return f(self);
    return 0;
}

__attribute__((dllexport)) unsigned long long SteamAPI_ISteamUser_GetSteamIDA(void* self) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return 0;
    typedef unsigned long long (*F)(void*);
    F f = (F)GetProcAddress(real, "SteamAPI_ISteamUser_GetSteamID");
    if (f) return f(self);
    return 0;
}

__attribute__((dllexport)) unsigned int SteamAPI_ISteamUser_GetAuthSessionTicketA(void* self, void* pTicket, int cbMaxTicket, unsigned int* pcbTicket, void* pSteamNetworkingIdentity) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return 0;
    typedef unsigned int (*F)(void*, void*, int, unsigned int*, void*);
    F f = (F)GetProcAddress(real, "SteamAPI_ISteamUser_GetAuthSessionTicket");
    if (f) return f(self, pTicket, cbMaxTicket, pcbTicket, pSteamNetworkingIdentity);
    return 0;
}

__attribute__((dllexport)) void SteamAPI_ISteamUser_CancelAuthTicketA(void* self, unsigned int hAuthTicket) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return;
    typedef void (*F)(void*, unsigned int);
    F f = (F)GetProcAddress(real, "SteamAPI_ISteamUser_CancelAuthTicket");
    if (f) f(self, hAuthTicket);
}

// ISteamFriends "A" variants
__attribute__((dllexport)) const char* SteamAPI_ISteamFriends_GetPersonaNameA(void* self) {
    return SteamAPI_ISteamFriends_GetPersonaName(self);
}

__attribute__((dllexport)) bool SteamAPI_ISteamFriends_SetRichPresenceA(void* self, const char* pchKey, const char* pchValue) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return false;
    typedef bool (*F)(void*, const char*, const char*);
    F f = (F)GetProcAddress(real, "SteamAPI_ISteamFriends_SetRichPresence");
    if (f) return f(self, pchKey, pchValue);
    return false;
}

__attribute__((dllexport)) void SteamAPI_ISteamFriends_ActivateGameOverlayA(void* self, const char* pchDialog) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return;
    typedef void (*F)(void*, const char*);
    F f = (F)GetProcAddress(real, "SteamAPI_ISteamFriends_ActivateGameOverlay");
    if (f) f(self, pchDialog);
}

__attribute__((dllexport)) void SteamAPI_ISteamFriends_ActivateGameOverlayToUserA(void* self, const char* pchDialog, unsigned long long steamID) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return;
    typedef void (*F)(void*, const char*, unsigned long long);
    F f = (F)GetProcAddress(real, "SteamAPI_ISteamFriends_ActivateGameOverlayToUser");
    if (f) f(self, pchDialog, steamID);
}

__attribute__((dllexport)) void SteamAPI_ISteamFriends_ActivateGameOverlayInviteDialogA(void* self, unsigned long long steamIDLobby) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return;
    typedef void (*F)(void*, unsigned long long);
    F f = (F)GetProcAddress(real, "SteamAPI_ISteamFriends_ActivateGameOverlayInviteDialog");
    if (f) f(self, steamIDLobby);
}

// ISteamMatchmaking "A" variants
__attribute__((dllexport)) unsigned long long SteamAPI_ISteamMatchmaking_GetLobbyOwnerA(void* self, unsigned long long steamIDLobby) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return 0;
    typedef unsigned long long (*F)(void*, unsigned long long);
    F f = (F)GetProcAddress(real, "SteamAPI_ISteamMatchmaking_GetLobbyOwner");
    if (f) return f(self, steamIDLobby);
    return 0;
}

__attribute__((dllexport)) void SteamAPI_ISteamMatchmaking_LeaveLobbyA(void* self, unsigned long long steamIDLobby) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return;
    typedef void (*F)(void*, unsigned long long);
    F f = (F)GetProcAddress(real, "SteamAPI_ISteamMatchmaking_LeaveLobby");
    if (f) f(self, steamIDLobby);
}

__attribute__((dllexport)) unsigned long long SteamAPI_ISteamMatchmaking_CreateLobbyA(void* self, int eLobbyType, int cMaxMembers) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return 0;
    typedef unsigned long long (*F)(void*, int, int);
    F f = (F)GetProcAddress(real, "SteamAPI_ISteamMatchmaking_CreateLobby");
    if (f) return f(self, eLobbyType, cMaxMembers);
    return 0;
}

__attribute__((dllexport)) unsigned long long SteamAPI_ISteamMatchmaking_JoinLobbyA(void* self, unsigned long long steamIDLobby) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return 0;
    typedef unsigned long long (*F)(void*, unsigned long long);
    F f = (F)GetProcAddress(real, "SteamAPI_ISteamMatchmaking_JoinLobby");
    if (f) return f(self, steamIDLobby);
    return 0;
}

__attribute__((dllexport)) bool SteamAPI_ISteamMatchmaking_SetLobbyJoinableA(void* self, unsigned long long steamIDLobby, bool bLobbyJoinable) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return false;
    typedef bool (*F)(void*, unsigned long long, bool);
    F f = (F)GetProcAddress(real, "SteamAPI_ISteamMatchmaking_SetLobbyJoinable");
    if (f) return f(self, steamIDLobby, bLobbyJoinable);
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamMatchmaking_SetLobbyDataA(void* self, unsigned long long steamIDLobby, const char* pchKey, const char* pchValue) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return false;
    typedef bool (*F)(void*, unsigned long long, const char*, const char*);
    F f = (F)GetProcAddress(real, "SteamAPI_ISteamMatchmaking_SetLobbyData");
    if (f) return f(self, steamIDLobby, pchKey, pchValue);
    return false;
}

__attribute__((dllexport)) const char* SteamAPI_ISteamMatchmaking_GetLobbyDataA(void* self, unsigned long long steamIDLobby, const char* pchKey) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return "";
    typedef const char* (*F)(void*, unsigned long long, const char*);
    F f = (F)GetProcAddress(real, "SteamAPI_ISteamMatchmaking_GetLobbyData");
    if (f) return f(self, steamIDLobby, pchKey);
    return "";
}

// ISteamClient "A" variants only (base functions exist in generated_forwards.cpp)
__attribute__((dllexport)) void* SteamAPI_ISteamClient_GetISteamUserA(void* self, int hSteamUser, int hSteamPipe, const char* pchVersion) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return nullptr;
    typedef void* (*F)(void*, int, int, const char*);
    F f = (F)GetProcAddress(real, "SteamAPI_ISteamClient_GetISteamUser");
    if (f) return f(self, hSteamUser, hSteamPipe, pchVersion);
    return nullptr;
}

__attribute__((dllexport)) void* SteamAPI_ISteamClient_GetISteamFriendsA(void* self, int hSteamUser, int hSteamPipe, const char* pchVersion) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return nullptr;
    typedef void* (*F)(void*, int, int, const char*);
    F f = (F)GetProcAddress(real, "SteamAPI_ISteamClient_GetISteamFriends");
    if (f) return f(self, hSteamUser, hSteamPipe, pchVersion);
    return nullptr;
}

__attribute__((dllexport)) void* SteamAPI_ISteamClient_GetISteamMatchmakingA(void* self, int hSteamUser, int hSteamPipe, const char* pchVersion) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return nullptr;
    typedef void* (*F)(void*, int, int, const char*);
    F f = (F)GetProcAddress(real, "SteamAPI_ISteamClient_GetISteamMatchmaking");
    if (f) return f(self, hSteamUser, hSteamPipe, pchVersion);
    return nullptr;
}

__attribute__((dllexport)) void* SteamAPI_ISteamClient_GetISteamMatchmakingServersA(void* self, int hSteamUser, int hSteamPipe, const char* pchVersion) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return nullptr;
    typedef void* (*F)(void*, int, int, const char*);
    F f = (F)GetProcAddress(real, "SteamAPI_ISteamClient_GetISteamMatchmakingServers");
    if (f) return f(self, hSteamUser, hSteamPipe, pchVersion);
    return nullptr;
}

__attribute__((dllexport)) void* SteamAPI_ISteamClient_GetISteamUserStatsA(void* self, int hSteamUser, int hSteamPipe, const char* pchVersion) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return nullptr;
    typedef void* (*F)(void*, int, int, const char*);
    F f = (F)GetProcAddress(real, "SteamAPI_ISteamClient_GetISteamUserStats");
    if (f) return f(self, hSteamUser, hSteamPipe, pchVersion);
    return nullptr;
}

__attribute__((dllexport)) void* SteamAPI_ISteamClient_GetISteamAppsA(void* self, int hSteamUser, int hSteamPipe, const char* pchVersion) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return nullptr;
    typedef void* (*F)(void*, int, int, const char*);
    F f = (F)GetProcAddress(real, "SteamAPI_ISteamClient_GetISteamApps");
    if (f) return f(self, hSteamUser, hSteamPipe, pchVersion);
    return nullptr;
}

__attribute__((dllexport)) void* SteamAPI_ISteamClient_GetISteamNetworkingA(void* self, int hSteamUser, int hSteamPipe, const char* pchVersion) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return nullptr;
    typedef void* (*F)(void*, int, int, const char*);
    F f = (F)GetProcAddress(real, "SteamAPI_ISteamClient_GetISteamNetworking");
    if (f) return f(self, hSteamUser, hSteamPipe, pchVersion);
    return nullptr;
}

__attribute__((dllexport)) void* SteamAPI_ISteamClient_GetISteamRemoteStorageA(void* self, int hSteamUser, int hSteamPipe, const char* pchVersion) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return nullptr;
    typedef void* (*F)(void*, int, int, const char*);
    F f = (F)GetProcAddress(real, "SteamAPI_ISteamClient_GetISteamRemoteStorage");
    if (f) return f(self, hSteamUser, hSteamPipe, pchVersion);
    return nullptr;
}

__attribute__((dllexport)) void* SteamAPI_ISteamClient_GetISteamScreenshotsA(void* self, int hSteamUser, int hSteamPipe, const char* pchVersion) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return nullptr;
    typedef void* (*F)(void*, int, int, const char*);
    F f = (F)GetProcAddress(real, "SteamAPI_ISteamClient_GetISteamScreenshots");
    if (f) return f(self, hSteamUser, hSteamPipe, pchVersion);
    return nullptr;
}

__attribute__((dllexport)) void* SteamAPI_ISteamClient_GetISteamGameSearchA(void* self, int hSteamUser, int hSteamPipe, const char* pchVersion) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return nullptr;
    typedef void* (*F)(void*, int, int, const char*);
    F f = (F)GetProcAddress(real, "SteamAPI_ISteamClient_GetISteamGameSearch");
    if (f) return f(self, hSteamUser, hSteamPipe, pchVersion);
    return nullptr;
}

__attribute__((dllexport)) void* SteamAPI_ISteamClient_GetISteamHTTPA(void* self, int hSteamUser, int hSteamPipe, const char* pchVersion) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return nullptr;
    typedef void* (*F)(void*, int, int, const char*);
    F f = (F)GetProcAddress(real, "SteamAPI_ISteamClient_GetISteamHTTP");
    if (f) return f(self, hSteamUser, hSteamPipe, pchVersion);
    return nullptr;
}

__attribute__((dllexport)) void* SteamAPI_ISteamClient_GetISteamUGCA(void* self, int hSteamUser, int hSteamPipe, const char* pchVersion) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return nullptr;
    typedef void* (*F)(void*, int, int, const char*);
    F f = (F)GetProcAddress(real, "SteamAPI_ISteamClient_GetISteamUGC");
    if (f) return f(self, hSteamUser, hSteamPipe, pchVersion);
    return nullptr;
}

__attribute__((dllexport)) void* SteamAPI_ISteamClient_GetISteamMusicA(void* self, int hSteamUser, int hSteamPipe, const char* pchVersion) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return nullptr;
    typedef void* (*F)(void*, int, int, const char*);
    F f = (F)GetProcAddress(real, "SteamAPI_ISteamClient_GetISteamMusic");
    if (f) return f(self, hSteamUser, hSteamPipe, pchVersion);
    return nullptr;
}

__attribute__((dllexport)) void* SteamAPI_ISteamClient_GetISteamUtilsA(void* self, int hSteamPipe, const char* pchVersion) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return nullptr;
    typedef void* (*F)(void*, int, const char*);
    F f = (F)GetProcAddress(real, "SteamAPI_ISteamClient_GetISteamUtils");
    if (f) return f(self, hSteamPipe, pchVersion);
    return nullptr;
}

// SteamNetworkingIdentity "A" variant
__attribute__((dllexport)) void SteamAPI_SteamNetworkingIdentity_SetSteamIDA(void* self, unsigned long long steamID) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return;
    typedef void (*F)(void*, unsigned long long);
    F f = (F)GetProcAddress(real, "SteamAPI_SteamNetworkingIdentity_SetSteamID");
    if (f) f(self, steamID);
}

// ISteamClient "A" variants - Additional interfaces
__attribute__((dllexport)) void* SteamAPI_ISteamClient_GetISteamAppListA(void* self, int hSteamUser, int hSteamPipe, const char* pchVersion) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return nullptr;
    typedef void* (*F)(void*, int, int, const char*);
    F f = (F)GetProcAddress(real, "SteamAPI_ISteamClient_GetISteamAppList");
    if (f) return f(self, hSteamUser, hSteamPipe, pchVersion);
    return nullptr;
}

__attribute__((dllexport)) void* SteamAPI_ISteamClient_GetISteamControllerA(void* self, int hSteamUser, int hSteamPipe, const char* pchVersion) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return nullptr;
    typedef void* (*F)(void*, int, int, const char*);
    F f = (F)GetProcAddress(real, "SteamAPI_ISteamClient_GetISteamController");
    if (f) return f(self, hSteamUser, hSteamPipe, pchVersion);
    return nullptr;
}

__attribute__((dllexport)) void* SteamAPI_ISteamClient_GetISteamMusicRemoteA(void* self, int hSteamUser, int hSteamPipe, const char* pchVersion) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return nullptr;
    typedef void* (*F)(void*, int, int, const char*);
    F f = (F)GetProcAddress(real, "SteamAPI_ISteamClient_GetISteamMusicRemote");
    if (f) return f(self, hSteamUser, hSteamPipe, pchVersion);
    return nullptr;
}

__attribute__((dllexport)) void* SteamAPI_ISteamClient_GetISteamHTMLSurfaceA(void* self, int hSteamUser, int hSteamPipe, const char* pchVersion) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return nullptr;
    typedef void* (*F)(void*, int, int, const char*);
    F f = (F)GetProcAddress(real, "SteamAPI_ISteamClient_GetISteamHTMLSurface");
    if (f) return f(self, hSteamUser, hSteamPipe, pchVersion);
    return nullptr;
}

__attribute__((dllexport)) void* SteamAPI_ISteamClient_GetISteamInventoryA(void* self, int hSteamUser, int hSteamPipe, const char* pchVersion) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return nullptr;
    typedef void* (*F)(void*, int, int, const char*);
    F f = (F)GetProcAddress(real, "SteamAPI_ISteamClient_GetISteamInventory");
    if (f) return f(self, hSteamUser, hSteamPipe, pchVersion);
    return nullptr;
}

__attribute__((dllexport)) void* SteamAPI_ISteamClient_GetISteamVideoA(void* self, int hSteamUser, int hSteamPipe, const char* pchVersion) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return nullptr;
    typedef void* (*F)(void*, int, int, const char*);
    F f = (F)GetProcAddress(real, "SteamAPI_ISteamClient_GetISteamVideo");
    if (f) return f(self, hSteamUser, hSteamPipe, pchVersion);
    return nullptr;
}

__attribute__((dllexport)) void* SteamAPI_ISteamClient_GetISteamParentalSettingsA(void* self, int hSteamUser, int hSteamPipe, const char* pchVersion) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return nullptr;
    typedef void* (*F)(void*, int, int, const char*);
    F f = (F)GetProcAddress(real, "SteamAPI_ISteamClient_GetISteamParentalSettings");
    if (f) return f(self, hSteamUser, hSteamPipe, pchVersion);
    return nullptr;
}

__attribute__((dllexport)) void* SteamAPI_ISteamClient_GetISteamInputA(void* self, int hSteamUser, int hSteamPipe, const char* pchVersion) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return nullptr;
    typedef void* (*F)(void*, int, int, const char*);
    F f = (F)GetProcAddress(real, "SteamAPI_ISteamClient_GetISteamInput");
    if (f) return f(self, hSteamUser, hSteamPipe, pchVersion);
    return nullptr;
}

__attribute__((dllexport)) void* SteamAPI_ISteamClient_GetISteamPartiesA(void* self, int hSteamUser, int hSteamPipe, const char* pchVersion) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return nullptr;
    typedef void* (*F)(void*, int, int, const char*);
    F f = (F)GetProcAddress(real, "SteamAPI_ISteamClient_GetISteamParties");
    if (f) return f(self, hSteamUser, hSteamPipe, pchVersion);
    return nullptr;
}

__attribute__((dllexport)) void* SteamAPI_ISteamClient_GetISteamRemotePlayA(void* self, int hSteamUser, int hSteamPipe, const char* pchVersion) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return nullptr;
    typedef void* (*F)(void*, int, int, const char*);
    F f = (F)GetProcAddress(real, "SteamAPI_ISteamClient_GetISteamRemotePlay");
    if (f) return f(self, hSteamUser, hSteamPipe, pchVersion);
    return nullptr;
}

__attribute__((dllexport)) void* SteamAPI_ISteamClient_GetISteamGameServerStatsA(void* self, int hSteamUser, int hSteamPipe, const char* pchVersion) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return nullptr;
    typedef void* (*F)(void*, int, int, const char*);
    F f = (F)GetProcAddress(real, "SteamAPI_ISteamClient_GetISteamGameServerStats");
    if (f) return f(self, hSteamUser, hSteamPipe, pchVersion);
    return nullptr;
}

__attribute__((dllexport)) void* SteamAPI_ISteamClient_GetISteamGameServerA(void* self, int hSteamUser, int hSteamPipe, const char* pchVersion) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return nullptr;
    typedef void* (*F)(void*, int, int, const char*);
    F f = (F)GetProcAddress(real, "SteamAPI_ISteamClient_GetISteamGameServer");
    if (f) return f(self, hSteamUser, hSteamPipe, pchVersion);
    return nullptr;
}

// ISteamUGC "A" variants - Critical for Workshop support
__attribute__((dllexport)) unsigned int SteamAPI_ISteamUGC_GetNumSubscribedItemsA(void* self) {
    // Old SDK signature without bIncludeLocallyDisabled parameter
    HMODULE real = LoadRealSteamAPI();
    if (!real) return 0;
    // Try new signature first
    typedef unsigned int (*FNew)(void*, bool);
    FNew fNew = (FNew)GetProcAddress(real, "SteamAPI_ISteamUGC_GetNumSubscribedItems");
    if (fNew) return fNew(self, false);
    return 0;
}

__attribute__((dllexport)) unsigned int SteamAPI_ISteamUGC_GetSubscribedItemsA(void* self, unsigned long long* pvecPublishedFileID, unsigned int cMaxEntries) {
    // Old SDK signature without bIncludeLocallyDisabled parameter
    HMODULE real = LoadRealSteamAPI();
    if (!real) return 0;
    typedef unsigned int (*FNew)(void*, unsigned long long*, unsigned int, bool);
    FNew fNew = (FNew)GetProcAddress(real, "SteamAPI_ISteamUGC_GetSubscribedItems");
    if (fNew) return fNew(self, pvecPublishedFileID, cMaxEntries, false);
    return 0;
}

__attribute__((dllexport)) unsigned int SteamAPI_ISteamUGC_GetItemStateA(void* self, unsigned long long nPublishedFileID) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return 0;
    typedef unsigned int (*F)(void*, unsigned long long);
    F f = (F)GetProcAddress(real, "SteamAPI_ISteamUGC_GetItemState");
    if (f) return f(self, nPublishedFileID);
    return 0;
}

__attribute__((dllexport)) bool SteamAPI_ISteamUGC_GetItemInstallInfoA(void* self, unsigned long long nPublishedFileID, unsigned long long* punSizeOnDisk, char* pchFolder, unsigned int cchFolderSize, unsigned int* punTimeStamp) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return false;
    typedef bool (*F)(void*, unsigned long long, unsigned long long*, char*, unsigned int, unsigned int*);
    F f = (F)GetProcAddress(real, "SteamAPI_ISteamUGC_GetItemInstallInfo");
    if (f) return f(self, nPublishedFileID, punSizeOnDisk, pchFolder, cchFolderSize, punTimeStamp);
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamUGC_GetItemDownloadInfoA(void* self, unsigned long long nPublishedFileID, unsigned long long* punBytesDownloaded, unsigned long long* punBytesTotal) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return false;
    typedef bool (*F)(void*, unsigned long long, unsigned long long*, unsigned long long*);
    F f = (F)GetProcAddress(real, "SteamAPI_ISteamUGC_GetItemDownloadInfo");
    if (f) return f(self, nPublishedFileID, punBytesDownloaded, punBytesTotal);
    return false;
}

// ISteamUtils "A" variants
__attribute__((dllexport)) bool SteamAPI_ISteamUtils_IsAPICallCompletedA(void* self, unsigned long long hSteamAPICall, bool* pbFailed) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return false;
    typedef bool (*F)(void*, unsigned long long, bool*);
    F f = (F)GetProcAddress(real, "SteamAPI_ISteamUtils_IsAPICallCompleted");
    if (f) return f(self, hSteamAPICall, pbFailed);
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamUtils_GetAPICallResultA(void* self, unsigned long long hSteamAPICall, void* pCallback, int cubCallback, int iCallbackExpected, bool* pbFailed) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return false;
    typedef bool (*F)(void*, unsigned long long, void*, int, int, bool*);
    F f = (F)GetProcAddress(real, "SteamAPI_ISteamUtils_GetAPICallResult");
    if (f) return f(self, hSteamAPICall, pCallback, cubCallback, iCallbackExpected, pbFailed);
    return false;
}

__attribute__((dllexport)) unsigned int SteamAPI_ISteamUtils_GetAppIDA(void* self) {
    // Return RealAppID to game instead of forwarding to real Steam
    unsigned int realAppID = GetRealAppID();
    Log("[SpacewarWrapper] SteamAPI_ISteamUtils_GetAppID() -> %u (RealAppID)", realAppID);
    return realAppID;
}

// Non-A variant
__attribute__((dllexport)) unsigned int SteamAPI_ISteamUtils_GetAppID(void* self) {
    unsigned int realAppID = GetRealAppID();
    Log("[SpacewarWrapper] SteamAPI_ISteamUtils_GetAppID() -> %u (RealAppID)", realAppID);
    return realAppID;
}

// ISteamApps::GetAppID flat API
__attribute__((dllexport)) unsigned int SteamAPI_ISteamApps_GetAppID(void* self) {
    unsigned int realAppID = GetRealAppID();
    Log("[SpacewarWrapper] SteamAPI_ISteamApps_GetAppID() -> %u (RealAppID)", realAppID);
    return realAppID;
}

} // extern "C"


// =====================================================
// GetProcAddress Hook - Smart fallback for SDK compatibility
// =====================================================

// g_hThisDll is declared earlier in the file (forward declaration)
typedef FARPROC (WINAPI *GetProcAddress_t)(HMODULE, LPCSTR);
static GetProcAddress_t g_OrigGetProcAddress = nullptr;

// Cache for logged missing functions (avoid spam)
static char g_LoggedMissing[256][64] = {0};
static int g_LoggedMissingCount = 0;

static bool IsAlreadyLogged(const char* name) {
    for (int i = 0; i < g_LoggedMissingCount && i < 256; i++) {
        if (strcmp(g_LoggedMissing[i], name) == 0) return true;
    }
    return false;
}

static void AddToLogged(const char* name) {
    if (g_LoggedMissingCount < 256) {
        strncpy(g_LoggedMissing[g_LoggedMissingCount], name, 63);
        g_LoggedMissing[g_LoggedMissingCount][63] = '\0';
        g_LoggedMissingCount++;
    }
}

FARPROC WINAPI Hooked_GetProcAddress(HMODULE hModule, LPCSTR lpProcName) {
    // Only intercept calls to our wrapper DLL
    if (hModule == g_hThisDll && lpProcName && ((uintptr_t)lpProcName > 0xFFFF)) {
        // Skip Unity plugin functions (not Steam related)
        if (strncmp(lpProcName, "Unity", 5) == 0) {
            return nullptr;
        }
        
        // 1. Try to find in wrapper first
        FARPROC result = g_OrigGetProcAddress(hModule, lpProcName);
        if (result) {
            return result;
        }
        
        // 2. If function ends with 'A', try without 'A'
        size_t len = strlen(lpProcName);
        if (len > 1 && lpProcName[len-1] == 'A') {
            char baseName[256];
            strncpy(baseName, lpProcName, len - 1);
            baseName[len - 1] = '\0';
            result = g_OrigGetProcAddress(hModule, baseName);
            if (result) {
                return result;
            }
        }
        
        // 3. If function doesn't end with 'A', try with 'A'
        if (len > 0 && lpProcName[len-1] != 'A') {
            char aName[256];
            snprintf(aName, sizeof(aName), "%sA", lpProcName);
            result = g_OrigGetProcAddress(hModule, aName);
            if (result) {
                return result;
            }
        }
        
        // 4. Try to find in real Steam DLL as fallback
        HMODULE real = LoadRealSteamAPI();
        if (real) {
            result = g_OrigGetProcAddress(real, lpProcName);
            if (result) {
                return result;
            }
            // Also try without 'A' suffix in real DLL
            if (len > 1 && lpProcName[len-1] == 'A') {
                char baseName[256];
                strncpy(baseName, lpProcName, len - 1);
                baseName[len - 1] = '\0';
                result = g_OrigGetProcAddress(real, baseName);
                if (result) {
                    return result;
                }
            }
        }
        
        // Log missing only once per function name
        if (!IsAlreadyLogged(lpProcName)) {
            Log("[GetProcAddress] MISSING: %s -> NULL!", lpProcName);
            AddToLogged(lpProcName);
        }
        return nullptr;
    }
    return g_OrigGetProcAddress(hModule, lpProcName);
}

// =====================================================
// DLL MAIN
// =====================================================

BOOL APIENTRY DllMain(HMODULE hModule, DWORD reason, LPVOID reserved) {
    switch (reason) {
    case DLL_PROCESS_ATTACH:
        DisableThreadLibraryCalls(hModule);
        g_hThisDll = hModule;
        SetupAppID();
        Log("[SpacewarWrapper] === DLL Loaded ===");
        if (MH_Initialize() == MH_OK) {
            Log("[SpacewarWrapper] MinHook Initialized");
            // Hook GetProcAddress for debugging
            if (MH_CreateHookApi(L"kernel32", "GetProcAddress", (void*)Hooked_GetProcAddress, (void**)&g_OrigGetProcAddress) == MH_OK) {
                MH_EnableHook(MH_ALL_HOOKS);
                Log("[SpacewarWrapper] GetProcAddress hooked for debugging");
            }
        }
        else Log("[SpacewarWrapper] MinHook Failed");
        break;
    case DLL_PROCESS_DETACH:
        MH_Uninitialize();
        Log("[SpacewarWrapper] === DLL Unloaded ===");
        break;
    }
    return TRUE;
}
