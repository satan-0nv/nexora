# Runs inside the virtual machine of boot_vm.py, started this time with the
# long-term kernel, as somebody would do when the main one no longer starts.
exec >/dev/ttyS0 2>&1
say() { printf 'PROBE %s\n' "$*"; }
printf '\n\n'
for _ in {1..90}; do systemctl is-active display-manager.service >/dev/null && break; sleep 1; done
sleep 10
say "fallback-kernel $(uname -r)"
say "fallback-failed $(systemctl --failed --plain --no-legend | awk '{ print $1 }' | tr '\n' ' ')"
say "fallback-network $(nmcli -t -f STATE general)"
say "login-screen $(systemctl is-active display-manager.service)"
sleep 4
systemctl poweroff
