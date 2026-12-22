#!/usr/bin/env bash
# Prints a real document, through the filters, into a file instead of a
# printer: once for a PostScript printer, once for one that wants pixels.
# Run as root in a disposable Arch container with the NEXORA print packages.
set -euo pipefail
trap 'echo "printing.sh: line $LINENO failed" >&2' ERR

[[ "$EUID" -eq 0 && -f /.dockerenv ]] || { echo "Only for disposable containers." >&2; exit 1; }
failed=0
printf 'FileDevice Yes\nSandboxing off\n' >>/etc/cups/cups-files.conf
sed -i 's/^LogLevel.*/LogLevel debug/' /etc/cups/cupsd.conf
ls -la /etc/cups
cupsd -t
mkdir -p /run/cups /var/log/cups
cupsd -f &
for _ in {1..20}; do lpstat -r 2>/dev/null | grep "is running" >/dev/null && break; sleep 0.5; done
lpstat -r || { tail -n 30 /var/log/cups/error_log; exit 1; }
echo 'NEXORA prints' >/tmp/document.txt
for model in generic.ppd deskjet.ppd; do
    out="/var/spool/cups/$model.out"
    if lpadmin -p "${model%.ppd}" -E -v "file://$out" -m "drv:///sample.drv/$model" 2>/dev/null \
        && lp -d "${model%.ppd}" /tmp/document.txt; then
        for _ in {1..30}; do [[ -z "$(lpstat -o "${model%.ppd}" 2>/dev/null)" ]] && break; sleep 0.5; done
    fi
    if [[ -s "$out" ]]; then
        printf 'ok   prints with %s (%s bytes)\n' "$model" "$(stat -c %s "$out")"
    else
        printf 'FAIL prints with %s\n' "$model" >&2; failed=1
        lpstat -p "${model%.ppd}" || true
        grep -E '^[EW] |Job [0-9]+\].*(rror|not found|No such|stopped|exit|Permission)' /var/log/cups/error_log | tail -n 25 || true
    fi
done
pkill -x cupsd || true
exit "$failed"
