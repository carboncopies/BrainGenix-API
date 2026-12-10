#!/bin/bash
set -e
ToolsDir="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"

# Get Into Root Repo Dir
echo "[BG BUILD HELPER] - Entering Root Repo Directory"
cd ..


# Configure Build Type and Jobs
BuildType="Debug"
JOBS=""

while [[ $# -gt 0 ]]; do
  case $1 in
    -j|--jobs)
      JOBS="$2"
      shift # past argument
      shift # past value
      ;;
    Debug|Release|RelWithDebInfo|MinSizeRel)
      BuildType="$1"
      shift # past value
      ;;
    *)
      # Assume first unknown is jobs if it's a number
      if [[ $1 =~ ^[0-9]+$ ]]; then
        JOBS="$1"
      fi
      shift
      ;;
  esac
done

if [ -z "$JOBS" ]; then
    if [ "$(uname)" = "Darwin" ]; then
        JOBS=$(sysctl -n hw.ncpu 2>/dev/null || echo 4)
    else
        JOBS=$(nproc 2>/dev/null || echo 4)
    fi
fi

echo "[BG BUILD HELPER] - Building in $BuildType mode with $JOBS jobs."

# Delete Binary If Exists 
echo "[BG BUILD HELPER] - Checking If Binary Exists"
if [ -f "Binaries/BrainGenix-API" ]
then
    echo "[BG BUILD HELPER] - Removing Last Executable"
    rm Binaries/BrainGenix-API
else
    echo "[BG BUILD HELPER] - No Binaries To Clean"
fi

# Check If Build Type Correct
if grep -q $BuildType "Build/BuildType"
then
    echo "[BG BUILD HELPER] - Detected Matching Build Type"
else
    echo "[BG BUILD HELPER] - Build Type Mismatch, Cleaning First"
    rm -rf Build/
fi

if [ -d "Build" ] && [ ! -f "Build/build.ninja" ] && [ ! -f "Build/Makefile" ]
then
    echo "[BG BUILD HELPER] - Build Directory Is Incomplete, Cleaning First"
    rm -rf Build/
fi


# Check If Configuration Needs To Be Run
echo "[BG BUILD HELPER] - Checking If Build Directory Already Exists"
if [ -d "Build" ]
then 
    echo "[BG BUILD HELPER] - Build Directory Already Exists, Skipping Generation"
    cd Build
else 
    # Create Build Dir
    echo "[BG BUILD HELPER] - Creating Build Directory"
    mkdir -p Build

    # Enter Build Dir
    echo "[BG BUILD HELPER] - Entering Build Directory"
    cd Build

    # Make Only BrainGenix-API
    echo "[BG BUILD HELPER] - Configuring Build Files"
    if [ "$(uname)" = "Darwin" ]; then
        # Resolve paths
        NINJA_PATH=$(command -v ninja || true)
        if [ -z "$NINJA_PATH" ]; then
            echo "[BG BUILD HELPER] - Error: ninja not found in PATH"
            exit 1
        fi
        C_PATH=$(command -v clang || true)
        if [ -z "$C_PATH" ]; then
            echo "[BG BUILD HELPER] - Error: clang not found in PATH"
            exit 1
        fi
        CXX_PATH=$(command -v clang++ || true)
        if [ -z "$CXX_PATH" ]; then
            echo "[BG BUILD HELPER] - Error: clang++ not found in PATH"
            exit 1
        fi
        SDK_PATH=$(xcrun --show-sdk-path)
        if [ -z "$SDK_PATH" ] || [ ! -d "$SDK_PATH" ]; then
            echo "[BG BUILD HELPER] - Error: macOS SDK not found. Install or select Xcode Command Line Tools."
            exit 1
        fi

        # Keep old vcpkg ports buildable with newer CMake on macOS.
        export SDKROOT="$SDK_PATH"
        export CMAKE_POLICY_VERSION_MINIMUM=3.5
        export VCPKG_KEEP_ENV_VARS="CMAKE_POLICY_VERSION_MINIMUM;SDKROOT"

        cmake .. -G "Ninja" \
            -DCMAKE_MAKE_PROGRAM="$NINJA_PATH" \
            -DCMAKE_C_COMPILER="$C_PATH" \
            -DCMAKE_CXX_COMPILER="$CXX_PATH" \
            -DCMAKE_OSX_SYSROOT="$SDK_PATH" \
            -DCMAKE_BUILD_TYPE="$BuildType" \
            -DCMAKE_POLICY_VERSION_MINIMUM=3.5
    else
        # CMake 4 (e.g. on Ubuntu 26.04) refuses projects that claim to support CMake
        # older than 3.5, as some vcpkg ports do (yaml-cpp 0.8.0). This lets them build;
        # CMake 3 ignores it. VCPKG_KEEP_ENV_VARS passes it on to vcpkg's port builds.
        export CMAKE_POLICY_VERSION_MINIMUM=3.5
        export VCPKG_KEEP_ENV_VARS="${VCPKG_KEEP_ENV_VARS:+$VCPKG_KEEP_ENV_VARS;}CMAKE_POLICY_VERSION_MINIMUM"
        cmake .. -D CMAKE_BUILD_TYPE="$BuildType"
    fi

    # Set Config Var
    echo "[BG BUILD HELPER] - Saving Build Type Configuration Of $BuildType"
    echo "$BuildType" > "BuildType"
fi


# Build Files
echo "[BG BUILD HELPER] - Building, Please Wait. This may take some time"
cmake --build . -j $JOBS

# Tell admins what an API update still needs on this machine (prints nothing when all is well).
if command -v python3 >/dev/null 2>&1; then python3 "$ToolsDir/ManageUsers.py" check || true; fi

# Reached only when the build succeeded (set -e)
exit 0
