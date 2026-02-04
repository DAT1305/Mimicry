// Simple test program for achievement notification
// Compile: g++ -o test_achievement.exe test_achievement.cpp -L. -lsteam_api64

#include <windows.h>
#include <stdio.h>

// Steam API function pointers
typedef bool (*SetAchievementFunc)(void*, const char*);
typedef bool (*GetAchievementFunc)(void*, const char*, bool*);

int main() {
    printf("Loading steam_api64.dll...\n");
    
    HMODULE hSteam = LoadLibraryA("steam_api64.dll");
    if (!hSteam) {
        printf("Failed to load steam_api64.dll: %lu\n", GetLastError());
        return 1;
    }
    
    printf("DLL loaded successfully!\n");
    
    // Get function pointers
    SetAchievementFunc setAch = (SetAchievementFunc)GetProcAddress(hSteam, "SteamAPI_ISteamUserStats_SetAchievement");
    GetAchievementFunc getAch = (GetAchievementFunc)GetProcAddress(hSteam, "SteamAPI_ISteamUserStats_GetAchievement");
    
    if (!setAch) {
        printf("Failed to get SetAchievement function\n");
        return 1;
    }
    
    printf("Testing SetAchievement...\n");
    printf("You should see a notification popup!\n\n");
    
    // Test with a sample achievement
    bool result = setAch(nullptr, "ACH_WIN_ONE_GAME");
    printf("SetAchievement('ACH_WIN_ONE_GAME') returned: %s\n", result ? "true" : "false");
    
    // Wait for notification to show
    printf("\nWaiting 6 seconds for notification...\n");
    Sleep(6000);
    
    // Test another achievement
    printf("\nTesting second achievement...\n");
    result = setAch(nullptr, "ACH_WIN_100_GAMES");
    printf("SetAchievement('ACH_WIN_100_GAMES') returned: %s\n", result ? "true" : "false");
    
    Sleep(6000);
    
    FreeLibrary(hSteam);
    printf("\nTest complete!\n");
    return 0;
}
