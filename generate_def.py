"""
Generate DEF file with forwarded exports to steam_api64_original.dll
Uses Windows linker's export forwarding feature
"""

import re

# Read flat.cpp to get function names
flat_cpp_path = r"h:\steamui\gbe_fork\dll\flat.cpp"
dll_cpp_path = r"h:\steamui\gbe_fork\dll\dll.cpp"

def extract_functions(filepath):
    with open(filepath, 'r', encoding='utf-8') as f:
        content = f.read()
    
    # Match STEAMAPI_API function names
    pattern = r'STEAMAPI_API\s+\S+(?:\s*\*)*\s+(?:S_CALLTYPE\s+)?(\w+)\s*\('
    matches = re.findall(pattern, content)
    return set(matches)

functions = extract_functions(flat_cpp_path)
functions.update(extract_functions(dll_cpp_path))

# Functions to OVERRIDE (not forward)
override_functions = {
    'SteamAPI_RestartAppIfNecessary',  # Override to return false + set AppID 480
    'SteamAPI_Init',                    # Override to set AppID 480
    'SteamInternal_SteamAPI_Init',      # Override to set AppID 480
    'SteamAPI_InitFlat',                # Override to set AppID 480
}

print(f"Total functions: {len(functions)}")
print(f"Override functions: {len(override_functions)}")
print(f"Forward functions: {len(functions) - len(override_functions)}")

# Generate DEF file
def_content = """LIBRARY steam_api64
EXPORTS
    ; Functions we OVERRIDE (implemented in wrapper.cpp)
"""

for func in sorted(override_functions):
    if func in functions:
        def_content += f"    {func}\n"

def_content += """
    ; Functions FORWARDED to steam_api64_original.dll
"""

for func in sorted(functions):
    if func not in override_functions:
        # Forward syntax: funcname=otherdll.funcname
        def_content += f"    {func}=steam_api64_original.{func}\n"

output_path = r"h:\steamui\DepotDownloaderMod\SpacewarWrapper\steam_api64.def"
with open(output_path, 'w') as f:
    f.write(def_content)

print(f"\nGenerated: {output_path}")
print("Done!")
