"""
Generate ALL Steam API forwarding functions from GBE flat.cpp
This creates wrapper code that forwards every function to the real Steam API
Uses void* for all custom types to avoid needing Steam headers
"""

import re

# Read GBE flat.cpp
with open(r"h:\steamui\gbe_fork\dll\flat.cpp", "r", encoding="utf-8", errors="ignore") as f:
    content = f.read()

# Pattern to match function declarations
# STEAMAPI_API return_type function_name(params)
pattern = r'STEAMAPI_API\s+(\S+(?:\s*\*)?)\s+(\w+)\s*\(([^)]*)\)'

# Skip functions we already have
skip_functions = {
    'SteamAPI_RestartAppIfNecessary',
    'SteamAPI_Init',
    'SteamAPI_Shutdown',
    'SteamAPI_RunCallbacks',
    'SteamAPI_IsSteamRunning',
    'SteamAPI_GetHSteamPipe',
    'SteamAPI_GetHSteamUser',
    'SteamClient',
    'SteamUser',
    'SteamFriends',
    'SteamUtils',
    'SteamMatchmaking',
    'SteamApps',
    'SteamNetworking',
    'SteamUserStats',
    'SteamRemoteStorage',
    'SteamScreenshots',
    'SteamHTTP',
    'SteamController',
    'SteamUGC',
    'SteamAppList',
    'SteamMusic',
    'SteamMusicRemote',
    'SteamHTMLSurface',
    'SteamInventory',
    'SteamVideo',
    'SteamParentalSettings',
    'SteamInput',
    'SteamParties',
    'SteamRemotePlay',
    'SteamNetworkingSockets',
    'SteamNetworkingUtils',
    'SteamNetworkingMessages',
    'SteamMatchmakingServers',
    'SteamAPI_RegisterCallback',
    'SteamAPI_UnregisterCallback',
    'SteamAPI_RegisterCallResult',
    'SteamAPI_UnregisterCallResult',
    'SteamInternal_CreateInterface',
    'SteamInternal_FindOrCreateUserInterface',
    'SteamInternal_ContextInit',
    'SteamInternal_SteamAPI_Init',
    'SteamAPI_InitFlat',
    'SteamAPI_InitEx',
    # Manually overridden functions
    'SteamAPI_ISteamUtils_GetAppID',
    'SteamAPI_ISteamApps_BIsSubscribedApp',
    'SteamAPI_ISteamApps_BIsAppInstalled',
    'SteamAPI_ISteamApps_BIsDlcInstalled',
    
    # Accessors to hook
    'SteamApps',
    'SteamUtils',
    'SteamUser',
    'SteamClient',
}

# Simple type replacements to make code compile without headers
type_replace = {
    'ISteamClient*': 'void*',
    'ISteamUser*': 'void*',
    'ISteamFriends*': 'void*',
    'ISteamUtils*': 'void*',
    'ISteamMatchmaking*': 'void*',
    'ISteamApps*': 'void*',
    'ISteamNetworking*': 'void*',
    'ISteamUserStats*': 'void*',
    'ISteamRemoteStorage*': 'void*',
    'ISteamScreenshots*': 'void*',
    'ISteamHTTP*': 'void*',
    'ISteamController*': 'void*',
    'ISteamUGC*': 'void*',
    'ISteamAppList*': 'void*',
    'ISteamMusic*': 'void*',
    'ISteamMusicRemote*': 'void*',
    'ISteamHTMLSurface*': 'void*',
    'ISteamInventory*': 'void*',
    'ISteamVideo*': 'void*',
    'ISteamParentalSettings*': 'void*',
    'ISteamInput*': 'void*',
    'ISteamParties*': 'void*',
    'ISteamRemotePlay*': 'void*',
    'ISteamGameServer*': 'void*',
    'ISteamGameServerStats*': 'void*',
    'ISteamMatchmakingServers*': 'void*',
    'ISteamGameSearch*': 'void*',
    'ISteamNetworkingSockets*': 'void*',
    'ISteamNetworkingUtils*': 'void*',
    'ISteamNetworkingMessages*': 'void*',
    'HSteamPipe': 'int',
    'HSteamUser': 'int',
    'HAuthTicket': 'unsigned int',
    'HTTPRequestHandle': 'unsigned int',
    'HTTPCookieContainerHandle': 'unsigned int',
    'HHTMLBrowser': 'unsigned int',
    'SteamAPICall_t': 'unsigned long long',
    'uint64_steamid': 'unsigned long long',
    'uint64_gameid': 'unsigned long long',
    'AppId_t': 'unsigned int',
    'DepotId_t': 'unsigned int',
    'PublishedFileId_t': 'unsigned long long',
    'UGCHandle_t': 'unsigned long long',
    'UGCQueryHandle_t': 'unsigned long long',
    'UGCUpdateHandle_t': 'unsigned long long',
    'SteamLeaderboard_t': 'unsigned long long',
    'SteamLeaderboardEntries_t': 'unsigned long long',
    'ScreenshotHandle': 'unsigned int',
    'InputHandle_t': 'unsigned long long',
    'InputActionSetHandle_t': 'unsigned long long',
    'InputDigitalActionHandle_t': 'unsigned long long',
    'InputAnalogActionHandle_t': 'unsigned long long',
    'ControllerHandle_t': 'unsigned long long',
    'ControllerActionSetHandle_t': 'unsigned long long',
    'ControllerDigitalActionHandle_t': 'unsigned long long',
    'ControllerAnalogActionHandle_t': 'unsigned long long',
    'PartyBeaconID_t': 'unsigned long long',
    'steam_bool': 'bool',
    'uint32': 'unsigned int',
    'int32': 'int',
    'uint64': 'unsigned long long',
    'int64': 'long long',
    'uint16': 'unsigned short',
    'uint8': 'unsigned char',
    'EAccountType': 'int',
    'EVoiceResult': 'int',
    'EBeginAuthSessionResult': 'int',
    'EUserHasLicenseForAppResult': 'int',
    'EHTTPMethod': 'int',
    'SteamAPIWarningMessageHook_t': 'void*',
    'SteamIPAddress_t': 'void',
    'SteamNetworkingIdentity': 'void',
}

def simplify_type(t):
    """Replace complex types with simple ones"""
    t = t.strip()
    
    # Remove class/struct keywords
    t = re.sub(r'\bclass\s+', '', t)
    t = re.sub(r'\bstruct\s+', '', t)
    
    # Direct replacements
    for old, new in type_replace.items():
        t = t.replace(old, new)
    
    # CSteamID is a 64-bit value (uint64)
    if 'CSteamID' in t:
        if '*' in t:
            return 'void*'
        else:
            return 'unsigned long long'
    
    # CGameID is also 64-bit
    if 'CGameID' in t:
        if '*' in t:
            return 'void*'
        else:
            return 'unsigned long long'
    
    # Any remaining _t types (except basic ones) - use unsigned long long for handles
    if re.search(r'\b\w+_t\b', t) and t not in ('intptr_t', 'size_t'):
        if '*' in t or '&' in t:
            return 'void*'
        else:
            return 'unsigned long long'  # Handles are usually 64-bit
    
    # Any E prefix types (enums) or types starting with capital letter followed by lowercase
    if re.match(r'^E[A-Z]', t) or re.match(r'^[A-Z][a-z]\w*$', t):
        return 'int'
    
    # Any H prefix types (handles)
    if re.match(r'^H[A-Z]', t):
        return 'unsigned int'

    # Any F prefix types (function pointers)
    if re.match(r'^F[A-Z]', t):
        return 'void*'
        
    # RTime types
    if 'RTime32' in t: return 'unsigned int'
    if 'RTime64' in t: return 'unsigned long long'
    
    # Any ISteam* or Steam* types
    if 'ISteam' in t or ('Steam' in t and '*' in t):
        return 'void*'
    
    # Any complex class/struct types (CamelCase with pointers)
    if '*' in t and re.search(r'[A-Z][a-z]', t):
        return 'void*'
    
    # Any remaining C-prefixed types (C++ classes)
    if re.match(r'^C[A-Z]', t):
        return 'unsigned long long'  # Assume it's a value type like CSteamID
    
    return t

def simplify_params(params):
    """Simplify parameter types"""
    if not params or params == 'void':
        return '', ''
    
    result_decl = []
    result_call = []
    
    for i, p in enumerate(params.split(',')):
        p = p.strip()
        if not p:
            continue
        
        # Handle references - convert to pointers
        p = p.replace(' &', ' *').replace('& ', '* ')
        
        # Find param name (last word, possibly with *)
        parts = p.split()
        if len(parts) >= 2:
            param_name = parts[-1].strip('*[]')
            # Build type
            param_type = ' '.join(parts[:-1])
            if '*' in parts[-1]:
                param_type += ' *'
        else:
            param_name = f'arg{i}'
            param_type = p
        
        # Simplify the type
        param_type = simplify_type(param_type)
        
        # Make sure no void & happens
        if param_type == 'void' and '*' not in param_type:
            param_type = 'void*'
            
        result_decl.append(f"{param_type} {param_name}")
        result_call.append(param_name)
    
    return ', '.join(result_decl), ', '.join(result_call)

functions = []
seen_names = set()  # Track function names to avoid duplicates (overloads)
for match in re.finditer(pattern, content):
    ret_type = match.group(1).strip()
    func_name = match.group(2).strip()
    params = match.group(3).strip()
    
    if func_name in skip_functions:
        continue
    
    # Skip duplicate function names (C doesn't support overloading)
    if func_name in seen_names:
        continue
    seen_names.add(func_name)
    
    functions.append((ret_type, func_name, params))

print(f"Found {len(functions)} functions to forward")

# Generate C++ code
cpp_code = """
// =====================================================
// AUTO-GENERATED FORWARDING FUNCTIONS
// Generated from GBE flat.cpp
// All types simplified to void*/int/etc for MinGW compatibility
// =====================================================

"""

count = 0
for ret_type, func_name, params in functions:
    ret_type_simple = simplify_type(ret_type)
    params_decl, params_call = simplify_params(params)
    
    # Determine return handling
    if ret_type_simple in ('void', 'void '):
        ret_stmt = ""
        ret_default = "return;"
    elif '*' in ret_type_simple:
        ret_stmt = "return "
        ret_default = "return nullptr;"
    elif ret_type_simple in ('bool',):
        ret_stmt = "return "
        ret_default = "return false;"
    elif ret_type_simple in ('int', 'unsigned int', 'unsigned long long', 'long long', 'unsigned short'):
        ret_stmt = "return "
        ret_default = "return 0;"
    elif ret_type_simple in ('float', 'double'):
        ret_stmt = "return "
        ret_default = "return 0.0f;"
    else:
        ret_stmt = "return "
        ret_default = "return 0;"
    
    cpp_code += f"""__attribute__((dllexport)) {ret_type_simple} {func_name}({params_decl}) {{
    HMODULE real = LoadRealSteamAPI();
    if (!real) {{ {ret_default} }}
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: {func_name}");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "{func_name}");
    if (fn) {{
        typedef {ret_type_simple} (*F)({params_decl if params_decl else 'void'});
        {ret_stmt}((F)fn)({params_call});
    }}
    {ret_default}
}}

"""
    count += 1
    
    # Limit to first 2000 functions to include all
    if count >= 2000:
        break

print(f"Generated {count} forwarding functions")

# Save to file
with open(r"h:\steamui\DepotDownloaderMod\SpacewarWrapper\generated_forwards.cpp", "w") as f:
    f.write(cpp_code)

print("Saved to generated_forwards.cpp")
