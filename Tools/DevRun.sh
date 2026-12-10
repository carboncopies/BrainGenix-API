#!/bin/bash
ToolsDir="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"

# Enter Artifact/Binary Dir
cd ..
cd Binaries

# Function to handle the SIGINT signal (Ctrl+C)
handle_sigint() {
    echo "Exiting script..."
    exit 0
}

# Trap the SIGINT signal and call the handle_sigint function
trap handle_sigint SIGINT

# Tell admins what an API update still needs on this machine (prints nothing when all is well).
if command -v python3 >/dev/null 2>&1; then python3 "$ToolsDir/ManageUsers.py" check || true; fi

# Depending On Platform, Run
while true
do
    ./BrainGenix-API $1 $2 $3 $4
    # Add a 1-second delay before restarting
    sleep 1
done
