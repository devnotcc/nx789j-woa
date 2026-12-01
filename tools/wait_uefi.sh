for i in $(seq 1 ${1:-300}); do fastboot devices | grep -q fastboot && { echo "UEFI up $(date +%T)"; exit 0; }; sleep 2; done; echo "no UEFI"; exit 1
