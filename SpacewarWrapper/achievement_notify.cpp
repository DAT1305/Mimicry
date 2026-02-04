// =====================================================
// ACHIEVEMENT NOTIFICATION SYSTEM - gbe_fork style
// =====================================================

#include <windows.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <shlwapi.h>
#include <mmsystem.h>
#include <shellapi.h>

// External functions from wrapper.cpp
extern void Log(const char* fmt, ...);
extern HMODULE LoadRealSteamAPI();

// Achievement data structure
struct AchievementInfo {
    char name[128];
    char displayName[256];
    char description[512];
    char iconPath[MAX_PATH];
    bool unlocked;
    DWORD unlockTime;  // Unix timestamp when unlocked
};

// Global achievement storage
static AchievementInfo* g_Achievements = nullptr;
static int g_AchievementCount = 0;
static bool g_AchievementsLoaded = false;
static char g_AchievementJsonPath[MAX_PATH] = {0};
static char g_AchievementStatusPath[MAX_PATH] = {0};
static char g_DllDir[MAX_PATH] = {0};

// Get DLL directory
static const char* GetDllDirectory() {
    if (g_DllDir[0]) return g_DllDir;
    
    HMODULE hThis = GetModuleHandleA("steam_api64.dll");
    if (!hThis) hThis = GetModuleHandleA(NULL);
    GetModuleFileNameA(hThis, g_DllDir, MAX_PATH);
    char* lastSlash = strrchr(g_DllDir, '\\');
    if (lastSlash) *lastSlash = '\0';
    return g_DllDir;
}

// Get game root directory (where .exe is located)
static char g_GameRootDir[MAX_PATH] = {0};
static const char* GetGameRootDirectory() {
    if (g_GameRootDir[0]) return g_GameRootDir;
    
    // Get main executable path
    GetModuleFileNameA(NULL, g_GameRootDir, MAX_PATH);
    char* lastSlash = strrchr(g_GameRootDir, '\\');
    if (lastSlash) *lastSlash = '\0';
    return g_GameRootDir;
}

// Save achievement status to JSON file
static void SaveAchievementStatus() {
    if (!g_Achievements || g_AchievementCount == 0) return;
    
    FILE* f = fopen(g_AchievementStatusPath, "w");
    if (!f) {
        Log("[Achievement] Failed to save status to: %s", g_AchievementStatusPath);
        return;
    }
    
    fprintf(f, "{\n");
    bool first = true;
    for (int i = 0; i < g_AchievementCount; i++) {
        if (g_Achievements[i].unlocked) {
            if (!first) fprintf(f, ",\n");
            fprintf(f, "  \"%s\": { \"unlocked\": true, \"time\": %lu }", 
                g_Achievements[i].name, (unsigned long)g_Achievements[i].unlockTime);
            first = false;
        }
    }
    fprintf(f, "\n}\n");
    fclose(f);
    
    Log("[Achievement] Saved status to: %s", g_AchievementStatusPath);
}

// Load achievement status from JSON file
static void LoadAchievementStatus() {
    FILE* f = fopen(g_AchievementStatusPath, "r");
    if (!f) return;
    
    fseek(f, 0, SEEK_END);
    long size = ftell(f);
    fseek(f, 0, SEEK_SET);
    
    char* json = new char[size + 1];
    fread(json, 1, size, f);
    json[size] = '\0';
    fclose(f);
    
    // Parse status for each achievement
    int loadedCount = 0;
    for (int i = 0; i < g_AchievementCount; i++) {
        char searchKey[256];
        snprintf(searchKey, sizeof(searchKey), "\"%s\"", g_Achievements[i].name);
        
        const char* found = strstr(json, searchKey);
        if (found) {
            const char* unlockedStr = strstr(found, "\"unlocked\"");
            if (unlockedStr && strstr(unlockedStr, "true")) {
                g_Achievements[i].unlocked = true;
                loadedCount++;
                
                // Parse unlock time
                const char* timeStr = strstr(found, "\"time\"");
                if (timeStr) {
                    timeStr = strchr(timeStr, ':');
                    if (timeStr) {
                        g_Achievements[i].unlockTime = (DWORD)atol(timeStr + 1);
                    }
                }
            }
        }
    }
    
    delete[] json;
    Log("[Achievement] Loaded %d/%d unlocked achievements from status file", loadedCount, g_AchievementCount);
}

// Simple JSON parser for achievements.json
static void ParseAchievementsJson(const char* json) {
    int count = 0;
    const char* p = json;
    while ((p = strstr(p, "\"name\"")) != nullptr) { count++; p++; }
    if (count == 0) return;
    
    g_Achievements = new AchievementInfo[count];
    g_AchievementCount = 0;
    
    p = json;
    const char* nextName = nullptr;
    while ((p = strstr(p, "\"name\"")) != nullptr) {
        AchievementInfo& ach = g_Achievements[g_AchievementCount];
        memset(&ach, 0, sizeof(ach));
        
        nextName = strstr(p + 1, "\"name\"");
        if (!nextName) nextName = json + strlen(json);
        
        // Parse name
        const char* nameStart = strstr(p, ":") + 1;
        while (*nameStart == ' ' || *nameStart == '"') nameStart++;
        const char* nameEnd = strchr(nameStart, '"');
        if (nameEnd && nameEnd - nameStart < 127) {
            strncpy(ach.name, nameStart, nameEnd - nameStart);
        }
        
        // Parse displayName
        const char* dispStart = strstr(p, "\"displayName\"");
        if (dispStart && dispStart < nextName) {
            dispStart = strstr(dispStart, ":") + 1;
            while (*dispStart == ' ' || *dispStart == '"') dispStart++;
            const char* dispEnd = strchr(dispStart, '"');
            if (dispEnd && dispEnd - dispStart < 255) {
                strncpy(ach.displayName, dispStart, dispEnd - dispStart);
            }
        }
        
        // Parse description  
        const char* descStart = strstr(p, "\"description\"");
        if (descStart && descStart < nextName) {
            descStart = strstr(descStart, ":") + 1;
            while (*descStart == ' ' || *descStart == '"') descStart++;
            const char* descEnd = strchr(descStart, '"');
            if (descEnd && descEnd - descStart < 511) {
                strncpy(ach.description, descStart, descEnd - descStart);
            }
        }
        
        // Parse icon path
        const char* iconStart = strstr(p, "\"icon\"");
        if (iconStart && iconStart < nextName) {
            iconStart = strstr(iconStart, ":") + 1;
            while (*iconStart == ' ' || *iconStart == '"') iconStart++;
            const char* iconEnd = strchr(iconStart, '"');
            if (iconEnd && iconEnd - iconStart < MAX_PATH - 1) {
                strncpy(ach.iconPath, iconStart, iconEnd - iconStart);
            }
        }
        
        g_AchievementCount++;
        p++;
        if (g_AchievementCount >= count) break;
    }
    
    Log("[Achievement] Loaded %d achievements from JSON", g_AchievementCount);
}

// Load achievements from JSON file
static void LoadAchievements() {
    if (g_AchievementsLoaded) return;
    g_AchievementsLoaded = true;
    
    const char* dllPath = GetDllDirectory();
    const char* gameRoot = GetGameRootDirectory();
    
    Log("[Achievement] DLL path: %s", dllPath);
    Log("[Achievement] Game root: %s", gameRoot);
    
    // Set status file path (prefer game root)
    snprintf(g_AchievementStatusPath, MAX_PATH, "%s\\steam_settings\\achievements_status.json", gameRoot);
    
    // Try multiple locations for achievements.json
    const char* searchPaths[] = {
        "%s\\steam_settings\\achievements.json",  // game root
        "%s\\achievements.json",                   // game root
    };
    const char* basePaths[] = { gameRoot, gameRoot, dllPath, dllPath };
    
    FILE* f = nullptr;
    for (int i = 0; i < 4; i++) {
        const char* base = (i < 2) ? gameRoot : dllPath;
        const char* fmt = searchPaths[i % 2];
        snprintf(g_AchievementJsonPath, MAX_PATH, fmt, base);
        f = fopen(g_AchievementJsonPath, "r");
        if (f) { 
            Log("[Achievement] Found: %s", g_AchievementJsonPath); 
            break; 
        }
    }
    
    if (!f) { 
        Log("[Achievement] No achievements.json found in game root or DLL folder"); 
        return; 
    }
    
    fseek(f, 0, SEEK_END);
    long size = ftell(f);
    fseek(f, 0, SEEK_SET);
    
    char* json = new char[size + 1];
    fread(json, 1, size, f);
    json[size] = '\0';
    fclose(f);
    
    ParseAchievementsJson(json);
    delete[] json;
    
    // Load saved unlock status
    LoadAchievementStatus();
}

static AchievementInfo* FindAchievement(const char* name) {
    LoadAchievements();
    
    // First try exact match on API name
    for (int i = 0; i < g_AchievementCount; i++) {
        if (_stricmp(g_Achievements[i].name, name) == 0) return &g_Achievements[i];
    }
    
    // Achievement not found - this means the JSON has wrong API names
    // Log for user to manually fix or auto-learn
    Log("[Achievement] Unknown achievement: %s (not in achievements.json)", name);
    
    // Auto-create entry for unknown achievement so notification still works
    // Reallocate array with one more slot
    AchievementInfo* newArray = new AchievementInfo[g_AchievementCount + 1];
    if (g_Achievements) {
        memcpy(newArray, g_Achievements, g_AchievementCount * sizeof(AchievementInfo));
        delete[] g_Achievements;
    }
    g_Achievements = newArray;
    
    // Add new achievement
    AchievementInfo& newAch = g_Achievements[g_AchievementCount];
    memset(&newAch, 0, sizeof(newAch));
    strncpy(newAch.name, name, sizeof(newAch.name) - 1);
    strncpy(newAch.displayName, name, sizeof(newAch.displayName) - 1);  // Use API name as display
    strcpy(newAch.description, "Achievement unlocked!");
    newAch.unlocked = false;
    
    g_AchievementCount++;
    Log("[Achievement] Auto-added unknown achievement: %s", name);
    
    return &newAch;
}

// Play achievement sound
static void PlayAchievementSound() {
    const char* gameRoot = GetGameRootDirectory();
    const char* dllPath = GetDllDirectory();
    
    char soundPath[MAX_PATH];
    
    // Try game root first, then DLL folder
    snprintf(soundPath, MAX_PATH, "%s\\steam_settings\\achievement.wav", gameRoot);
    if (GetFileAttributesA(soundPath) == INVALID_FILE_ATTRIBUTES) {
        snprintf(soundPath, MAX_PATH, "%s\\steam_settings\\achievement.wav", dllPath);
    }
    
    if (GetFileAttributesA(soundPath) != INVALID_FILE_ATTRIBUTES) {
        PlaySoundA(soundPath, NULL, SND_FILENAME | SND_ASYNC);
        Log("[Achievement] Playing sound: %s", soundPath);
    } else {
        PlaySoundA("SystemAsterisk", NULL, SND_ALIAS | SND_ASYNC);
        Log("[Achievement] Playing system sound (no achievement.wav found)");
    }
}


// =====================================================
// OVERLAY NOTIFICATION - gbe_fork style with queue
// =====================================================

static HWND g_OverlayWnd = nullptr;
static char g_OverlayTitle[256] = {0};
static char g_OverlayDesc[512] = {0};
static DWORD g_OverlayStartTime = 0;

// gbe_fork settings from configs.overlay.ini
static const DWORD OVERLAY_DURATION = 7000;      // 7 seconds
static const DWORD ANIMATION_DURATION = 350;     // 350ms
static const int OVERLAY_WIDTH = 400;
static const int OVERLAY_HEIGHT = 100;
static const int ICON_SIZE = 64;
static const int NOTIFICATION_ROUNDING = 10;
static const int NOTIFICATION_MARGIN = 5;

// Notification queue
struct NotificationItem {
    char title[256];
    char desc[512];
};
static NotificationItem g_NotificationQueue[32];
static int g_QueueHead = 0;
static int g_QueueTail = 0;
static CRITICAL_SECTION g_QueueLock;
static bool g_QueueLockInit = false;
static bool g_NotificationActive = false;
static HANDLE g_NotificationThread = nullptr;

#define WM_SHOW_ACHIEVEMENT (WM_USER + 100)
#define TIMER_ANIMATION 1
#define TIMER_HIDE 2

// gbe_fork colors: Notification_R=0.12, G=0.14, B=0.21
#define COLOR_BG RGB(31, 36, 54)
#define COLOR_BORDER RGB(50, 58, 80)
#define COLOR_HEADER RGB(140, 198, 101)  // Light green
#define COLOR_TITLE RGB(255, 255, 255)
#define COLOR_DESC RGB(170, 170, 170)

static int g_OverlayTargetX = 0;
static int g_OverlayTargetY = 0;

static LRESULT CALLBACK OverlayWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
        case WM_PAINT: {
            PAINTSTRUCT ps;
            HDC hdc = BeginPaint(hwnd, &ps);
            
            RECT rc;
            GetClientRect(hwnd, &rc);
            
            // Double buffering
            HDC memDC = CreateCompatibleDC(hdc);
            HBITMAP memBitmap = CreateCompatibleBitmap(hdc, rc.right, rc.bottom);
            HBITMAP oldBitmap = (HBITMAP)SelectObject(memDC, memBitmap);
            
            // Background
            HBRUSH bgBrush = CreateSolidBrush(COLOR_BG);
            FillRect(memDC, &rc, bgBrush);
            DeleteObject(bgBrush);
            
            // Rounded border
            HPEN borderPen = CreatePen(PS_SOLID, 1, COLOR_BORDER);
            HBRUSH nullBrush = (HBRUSH)GetStockObject(NULL_BRUSH);
            SelectObject(memDC, borderPen);
            SelectObject(memDC, nullBrush);
            RoundRect(memDC, 0, 0, rc.right, rc.bottom, NOTIFICATION_ROUNDING * 2, NOTIFICATION_ROUNDING * 2);
            DeleteObject(borderPen);
            
            SetBkMode(memDC, TRANSPARENT);
            
            int textX = 20 + ICON_SIZE + 15;
            
            // Trophy icon (fallback - no image loading for simplicity)
            SetTextColor(memDC, RGB(255, 215, 0));
            HFONT iconFont = CreateFontA(ICON_SIZE - 10, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                CLEARTYPE_QUALITY, DEFAULT_PITCH, "Segoe UI Emoji");
            HFONT oldFont = (HFONT)SelectObject(memDC, iconFont);
            RECT iconRc = {15, (rc.bottom - ICON_SIZE) / 2, 15 + ICON_SIZE, (rc.bottom + ICON_SIZE) / 2};
            DrawTextW(memDC, L"\U0001F3C6", -1, &iconRc, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
            SelectObject(memDC, oldFont);
            DeleteObject(iconFont);
            
            // "ACHIEVEMENT UNLOCKED" header
            SetTextColor(memDC, COLOR_HEADER);
            HFONT headerFont = CreateFontA(13, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE,
                DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                CLEARTYPE_QUALITY, DEFAULT_PITCH, "Segoe UI");
            SelectObject(memDC, headerFont);
            RECT headerRc = {textX, 15, rc.right - 15, 32};
            DrawTextA(memDC, "ACHIEVEMENT UNLOCKED", -1, &headerRc, DT_LEFT | DT_TOP);
            DeleteObject(headerFont);
            
            // Achievement title
            SetTextColor(memDC, COLOR_TITLE);
            HFONT titleFont = CreateFontA(20, 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE,
                DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                CLEARTYPE_QUALITY, DEFAULT_PITCH, "Segoe UI");
            SelectObject(memDC, titleFont);
            RECT titleRc = {textX, 35, rc.right - 15, 60};
            DrawTextA(memDC, g_OverlayTitle, -1, &titleRc, DT_LEFT | DT_TOP | DT_END_ELLIPSIS | DT_SINGLELINE);
            DeleteObject(titleFont);
            
            // Description
            SetTextColor(memDC, COLOR_DESC);
            HFONT descFont = CreateFontA(14, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                CLEARTYPE_QUALITY, DEFAULT_PITCH, "Segoe UI");
            SelectObject(memDC, descFont);
            RECT descRc = {textX, 60, rc.right - 15, rc.bottom - 10};
            DrawTextA(memDC, g_OverlayDesc, -1, &descRc, DT_LEFT | DT_TOP | DT_WORDBREAK | DT_END_ELLIPSIS);
            SelectObject(memDC, oldFont);
            DeleteObject(descFont);
            
            BitBlt(hdc, 0, 0, rc.right, rc.bottom, memDC, 0, 0, SRCCOPY);
            
            SelectObject(memDC, oldBitmap);
            DeleteObject(memBitmap);
            DeleteDC(memDC);
            
            EndPaint(hwnd, &ps);
            return 0;
        }
        
        case WM_TIMER:
            if (wParam == TIMER_ANIMATION) {
                DWORD elapsed = GetTickCount() - g_OverlayStartTime;
                if (elapsed < ANIMATION_DURATION) {
                    float progress = (float)elapsed / ANIMATION_DURATION;
                    progress = 1.0f - (1.0f - progress) * (1.0f - progress); // ease-out
                    
                    int screenW = GetSystemMetrics(SM_CXSCREEN);
                    int currentX = screenW + (int)((g_OverlayTargetX - screenW) * progress);
                    
                    SetWindowPos(hwnd, HWND_TOPMOST, currentX, g_OverlayTargetY, 0, 0, 
                        SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
                } else {
                    KillTimer(hwnd, TIMER_ANIMATION);
                    SetWindowPos(hwnd, HWND_TOPMOST, g_OverlayTargetX, g_OverlayTargetY, 0, 0,
                        SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
                }
            }
            else if (wParam == TIMER_HIDE) {
                KillTimer(hwnd, TIMER_HIDE);
                
                // Slide out
                DWORD startHide = GetTickCount();
                int screenW = GetSystemMetrics(SM_CXSCREEN);
                RECT wndRect;
                GetWindowRect(hwnd, &wndRect);
                int startX = wndRect.left;
                
                while (GetTickCount() - startHide < ANIMATION_DURATION) {
                    float progress = (float)(GetTickCount() - startHide) / ANIMATION_DURATION;
                    progress = progress * progress; // ease-in
                    
                    int currentX = startX + (int)((screenW + 10 - startX) * progress);
                    SetWindowPos(hwnd, HWND_TOPMOST, currentX, wndRect.top, 0, 0,
                        SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
                    Sleep(16);
                }
                
                ShowWindow(hwnd, SW_HIDE);
            }
            return 0;
            
        case WM_SHOW_ACHIEVEMENT: {
            int screenW = GetSystemMetrics(SM_CXSCREEN);
            int screenH = GetSystemMetrics(SM_CYSCREEN);
            g_OverlayTargetX = screenW - OVERLAY_WIDTH - NOTIFICATION_MARGIN;
            g_OverlayTargetY = screenH - OVERLAY_HEIGHT - 50;
            
            SetWindowPos(hwnd, HWND_TOPMOST, screenW + 10, g_OverlayTargetY, 
                OVERLAY_WIDTH, OVERLAY_HEIGHT, SWP_NOACTIVATE);
            
            ShowWindow(hwnd, SW_SHOWNOACTIVATE);
            InvalidateRect(hwnd, NULL, TRUE);
            
            g_OverlayStartTime = GetTickCount();
            SetTimer(hwnd, TIMER_ANIMATION, 16, NULL);
            SetTimer(hwnd, TIMER_HIDE, OVERLAY_DURATION, NULL);
            return 0;
        }
    }
    return DefWindowProcA(hwnd, msg, wParam, lParam);
}

static void CreateOverlayWindow() {
    if (g_OverlayWnd) return;
    
    WNDCLASSA wc = {0};
    wc.lpfnWndProc = OverlayWndProc;
    wc.hInstance = GetModuleHandleA(NULL);
    wc.lpszClassName = "GBEAchievementOverlay";
    wc.hCursor = LoadCursor(NULL, IDC_ARROW);
    RegisterClassA(&wc);
    
    g_OverlayWnd = CreateWindowExA(
        WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_NOACTIVATE,
        "GBEAchievementOverlay", "Achievement", WS_POPUP,
        0, 0, OVERLAY_WIDTH, OVERLAY_HEIGHT,
        NULL, NULL, GetModuleHandleA(NULL), NULL
    );
    
    SetLayeredWindowAttributes(g_OverlayWnd, 0, 250, LWA_ALPHA);
    Log("[Achievement] Overlay created (gbe_fork style)");
}

static DWORD WINAPI OverlayThreadProc(LPVOID param) {
    CreateOverlayWindow();
    PostMessageA(g_OverlayWnd, WM_SHOW_ACHIEVEMENT, 0, 0);
    
    MSG msg;
    DWORD startTime = GetTickCount();
    while (GetTickCount() - startTime < OVERLAY_DURATION + ANIMATION_DURATION + 500) {
        if (PeekMessageA(&msg, g_OverlayWnd, 0, 0, PM_REMOVE)) {
            TranslateMessage(&msg);
            DispatchMessageA(&msg);
        }
        Sleep(10);
    }
    return 0;
}

// Queue-based notification thread
static DWORD WINAPI NotificationQueueThread(LPVOID param) {
    Log("[Achievement] Notification queue thread started");
    
    while (true) {
        // Check if queue has items
        EnterCriticalSection(&g_QueueLock);
        bool hasItem = (g_QueueHead != g_QueueTail);
        if (hasItem) {
            // Copy item from queue
            strncpy(g_OverlayTitle, g_NotificationQueue[g_QueueHead].title, sizeof(g_OverlayTitle) - 1);
            strncpy(g_OverlayDesc, g_NotificationQueue[g_QueueHead].desc, sizeof(g_OverlayDesc) - 1);
            g_QueueHead = (g_QueueHead + 1) % 32;
        }
        LeaveCriticalSection(&g_QueueLock);
        
        if (!hasItem) {
            // Queue empty, exit thread
            g_NotificationActive = false;
            g_NotificationThread = nullptr;
            Log("[Achievement] Notification queue empty, thread exiting");
            return 0;
        }
        
        Log("[Achievement] Showing notification: %s", g_OverlayTitle);
        
        // Show notification
        CreateOverlayWindow();
        PostMessageA(g_OverlayWnd, WM_SHOW_ACHIEVEMENT, 0, 0);
        
        // Process messages for this notification
        MSG msg;
        DWORD startTime = GetTickCount();
        while (GetTickCount() - startTime < OVERLAY_DURATION + ANIMATION_DURATION + 500) {
            if (PeekMessageA(&msg, g_OverlayWnd, 0, 0, PM_REMOVE)) {
                TranslateMessage(&msg);
                DispatchMessageA(&msg);
            }
            Sleep(10);
        }
        
        // Small delay between notifications
        Sleep(300);
    }
    return 0;
}

static void ShowOverlayNotification(const char* title, const char* description) {
    // Initialize lock if needed
    if (!g_QueueLockInit) {
        InitializeCriticalSection(&g_QueueLock);
        g_QueueLockInit = true;
    }
    
    // Add to queue
    EnterCriticalSection(&g_QueueLock);
    int nextTail = (g_QueueTail + 1) % 32;
    if (nextTail != g_QueueHead) {  // Queue not full
        strncpy(g_NotificationQueue[g_QueueTail].title, title, sizeof(g_NotificationQueue[0].title) - 1);
        strncpy(g_NotificationQueue[g_QueueTail].desc, description, sizeof(g_NotificationQueue[0].desc) - 1);
        g_QueueTail = nextTail;
        Log("[Achievement] Queued notification: %s (queue size: %d)", title, 
            (g_QueueTail - g_QueueHead + 32) % 32);
    }
    
    // Start thread if not running
    if (!g_NotificationActive) {
        g_NotificationActive = true;
        g_NotificationThread = CreateThread(NULL, 0, NotificationQueueThread, NULL, 0, NULL);
        if (g_NotificationThread) {
            CloseHandle(g_NotificationThread);
        }
    }
    LeaveCriticalSection(&g_QueueLock);
}


// =====================================================
// STEAM API HOOKS
// =====================================================

extern "C" {

__attribute__((dllexport)) bool SteamAPI_ISteamUserStats_SetAchievement(void* self, const char* pchName) {
    Log("[Achievement] SetAchievement called: %s", pchName ? pchName : "NULL");
    
    AchievementInfo* ach = FindAchievement(pchName);
    
    if (ach && !ach->unlocked) {
        ach->unlocked = true;
        ach->unlockTime = (DWORD)time(NULL);  // Current Unix timestamp
        
        const char* title = ach->displayName[0] ? ach->displayName : pchName;
        const char* desc = ach->description[0] ? ach->description : "Achievement Unlocked!";
        
        Log("[Achievement] *** UNLOCKED: %s ***", title);
        Log("[Achievement] Description: %s", desc);
        
        // Save to file immediately
        SaveAchievementStatus();
        
        PlayAchievementSound();
        ShowOverlayNotification(title, desc);
    }
    
    HMODULE real = LoadRealSteamAPI();
    if (!real) return true;
    
    typedef bool (*F)(void*, const char*);
    F f = (F)GetProcAddress(real, "SteamAPI_ISteamUserStats_SetAchievement");
    if (f) return f(self, pchName);
    
    return true;
}

__attribute__((dllexport)) bool SteamAPI_ISteamUserStats_GetAchievement(void* self, const char* pchName, bool* pbAchieved) {
    Log("[Achievement] GetAchievement called: %s", pchName ? pchName : "NULL");
    
    AchievementInfo* ach = FindAchievement(pchName);
    if (ach && pbAchieved) {
        *pbAchieved = ach->unlocked;
        Log("[Achievement] GetAchievement %s -> %s (local)", pchName, ach->unlocked ? "true" : "false");
        return true;
    }
    
    HMODULE real = LoadRealSteamAPI();
    if (!real) return false;
    
    typedef bool (*F)(void*, const char*, bool*);
    F f = (F)GetProcAddress(real, "SteamAPI_ISteamUserStats_GetAchievement");
    if (f) {
        bool result = f(self, pchName, pbAchieved);
        Log("[Achievement] GetAchievement %s -> %s (Steam)", pchName, (pbAchieved && *pbAchieved) ? "true" : "false");
        return result;
    }
    
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamUserStats_ClearAchievement(void* self, const char* pchName) {
    Log("[Achievement] ClearAchievement: %s", pchName ? pchName : "NULL");
    
    AchievementInfo* ach = FindAchievement(pchName);
    if (ach && ach->unlocked) {
        ach->unlocked = false;
        ach->unlockTime = 0;
        SaveAchievementStatus();
    }
    
    HMODULE real = LoadRealSteamAPI();
    if (!real) return true;
    
    typedef bool (*F)(void*, const char*);
    F f = (F)GetProcAddress(real, "SteamAPI_ISteamUserStats_ClearAchievement");
    if (f) return f(self, pchName);
    
    return true;
}

// =====================================================
// HANDLER FUNCTIONS FOR VTABLE HOOKS (called from wrapper.cpp)
// =====================================================

__attribute__((dllexport)) bool HandleSetAchievement(const char* pchName) {
    Log("[Achievement] HandleSetAchievement called: %s", pchName ? pchName : "NULL");
    
    AchievementInfo* ach = FindAchievement(pchName);
    
    if (ach && !ach->unlocked) {
        ach->unlocked = true;
        ach->unlockTime = (DWORD)time(NULL);
        
        const char* title = ach->displayName[0] ? ach->displayName : pchName;
        const char* desc = ach->description[0] ? ach->description : "Achievement Unlocked!";
        
        Log("[Achievement] *** UNLOCKED: %s ***", title);
        Log("[Achievement] Description: %s", desc);
        
        SaveAchievementStatus();
        PlayAchievementSound();
        ShowOverlayNotification(title, desc);
    }
    
    return true;
}

__attribute__((dllexport)) bool HandleGetAchievement(const char* pchName, bool* pbAchieved) {
    Log("[Achievement] HandleGetAchievement called: %s", pchName ? pchName : "NULL");
    
    AchievementInfo* ach = FindAchievement(pchName);
    if (ach && pbAchieved) {
        *pbAchieved = ach->unlocked;
        Log("[Achievement] HandleGetAchievement %s -> %s", pchName, ach->unlocked ? "true" : "false");
    }
    
    return true;
}

} // extern "C"
