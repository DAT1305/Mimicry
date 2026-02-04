"""
Generate Steam API forwarding code from GBE's flat.cpp
This script parses function signatures and generates proxy code
"""

import re
import os

# Read flat.cpp
flat_cpp_path = r"h:\steamui\gbe_fork\dll\flat.cpp"
output_path = r"h:\steamui\DepotDownloaderMod\SpacewarWrapper\steam_api_proxy.cpp"
def_path = r"h:\steamui\DepotDownloaderMod\SpacewarWrapper\steam_api64.def"

with open(flat_cpp_path, 'r', encoding='utf-8') as f:
    content = f.read()

# Parse STEAMAPI_API function declarations
# Pattern: STEAMAPI_API <return_type> <function_name>( <params> )
pattern = r'STEAMAPI_API\s+(\S+(?:\s*\*)?)\s+(\w+)\s*\('

functions = []
matches = re.finditer(pattern, content)

for match in matches:
    return_type = match.group(1).strip()
    func_name = match.group(2).strip()
    functions.append((return_type, func_name))

# Remove duplicates
functions = list(set(functions))
functions.sort(key=lambda x: x[1])

print(f"Found {len(functions)} unique functions")

# Generate .def file for exports
def_content = """LIBRARY steam_api64
EXPORTS
"""

for ret_type, func_name in functions:
    def_content += f"    {func_name}\n"

with open(def_path, 'w') as f:
    f.write(def_content)

print(f"Generated: {def_path}")

# Generate forwarding C++ code
cpp_content = """// Auto-generated Steam API Proxy
// Forwards all calls to real steam_api64_original.dll

#define WIN32_LEAN_AND_MEAN
#include <windows.h>

static HMODULE g_RealSteamAPI = nullptr;

// Load real Steam API on first use
HMODULE GetRealSteamAPI() {
    if (!g_RealSteamAPI) {
        // Set Spacewar AppID
        SetEnvironmentVariableA("SteamAppId", "480");
        SetEnvironmentVariableA("SteamGameId", "480");
        
        g_RealSteamAPI = LoadLibraryA("steam_api64_original.dll");
        if (!g_RealSteamAPI) {
            // Try Steam folder
            char path[MAX_PATH];
            DWORD size = sizeof(path);
            HKEY hKey;
            if (RegOpenKeyExA(HKEY_CURRENT_USER, "Software\\\\Valve\\\\Steam", 0, KEY_READ, &hKey) == ERROR_SUCCESS) {
                if (RegQueryValueExA(hKey, "SteamPath", NULL, NULL, (LPBYTE)path, &size) == ERROR_SUCCESS) {
                    strcat_s(path, "\\\\steam_api64.dll");
                    g_RealSteamAPI = LoadLibraryA(path);
                }
                RegCloseKey(hKey);
            }
        }
    }
    return g_RealSteamAPI;
}

extern "C" {

// Override SteamAPI_RestartAppIfNecessary - ALWAYS return false, use AppID 480
__declspec(dllexport) bool SteamAPI_RestartAppIfNecessary(unsigned int appId) {
    SetEnvironmentVariableA("SteamAppId", "480");
    SetEnvironmentVariableA("SteamGameId", "480");
    return false; // Don't restart
}

"""

# Generate forwarding functions for all other functions
for ret_type, func_name in functions:
    if func_name == "SteamAPI_RestartAppIfNecessary":
        continue  # Already handled above
    
    # Determine if void return
    is_void = ret_type == "void"
    
    # Generate simple forwarder using GetProcAddress
    cpp_content += f"""
// Forward: {func_name}
__declspec(dllexport) {ret_type} {func_name}(...) {{
    typedef {ret_type} (*Func_t)(...);
    static Func_t realFunc = nullptr;
    if (!realFunc) {{
        realFunc = (Func_t)GetProcAddress(GetRealSteamAPI(), "{func_name}");
    }}
    if (realFunc) {{
        {"return " if not is_void else ""}realFunc();
    }}
    {"return {};" if not is_void else ""}
}}
"""

cpp_content += """
} // extern "C"

BOOL APIENTRY DllMain(HMODULE hModule, DWORD reason, LPVOID reserved) {
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(hModule);
        SetEnvironmentVariableA("SteamAppId", "480");
    }
    return TRUE;
}
"""

with open(output_path, 'w') as f:
    f.write(cpp_content)

print(f"Generated: {output_path}")
print("Done!")
