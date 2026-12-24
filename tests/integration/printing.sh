# Prints a real document, through the filters, to a pretend network printer
# (a program that listens on port 9100 and keeps what it receives): plain text and PDF, for a
# PostScript printer and for one that wants pixels.
# Run as root in a disposable Arch container with the NEXORA print packages
# and socat.
set -euo pipefail
trap 'echo "printing.sh: line $LINENO failed" >&2' ERR

[[ "$EUID" -eq 0 && -f /.dockerenv ]] || { echo "Only for disposable containers." >&2; exit 1; }
failed=0
work="$(mktemp -d)"
sed -i 's/^LogLevel.*/LogLevel debug/' /etc/cups/cupsd.conf
mkdir -p /run/cups /var/log/cups
cupsd -f 2>/dev/null &
server=$!
for _ in {1..20}; do lpstat -r 2>/dev/null | grep "is running" >/dev/null && break; sleep 0.5; done
lpstat -r || { tail -n 30 /var/log/cups/error_log; exit 1; }
echo 'NEXORA prints' >"$work/document.txt"
printf '%%!PS\n/Helvetica findfont 20 scalefont setfont 72 700 moveto (NEXORA prints) show showpage\n' >"$work/document.ps"
gs -q -dBATCH -dNOPAUSE -sDEVICE=pdfwrite -o "$work/document.pdf" "$work/document.ps"
chmod 755 "$work"
# Real drivers of older printers, by the name CUPS gives them.
lpinfo -m >"$work/models"
driver() { grep -iE "$1" "$work/models" | head -n 1 | cut -d' ' -f1; }
declare -A drivers=(
    [generic]=drv:///sample.drv/generic.ppd [deskjet]=drv:///sample.drv/deskjet.ppd
    [epson]="$(driver '^gutenprint.*Epson Stylus Photo R')" [canon]="$(driver '^gutenprint.*Canon (PIXMA )?MP')"
    [laserjet]="$(driver '^foomatic.*LaserJet_?4[^0-9].*ljet4')"
)
printf 'models: %s gutenprint, %s foomatic\n' "$(grep -c ^gutenprint "$work/models")" "$(grep -c ^foomatic "$work/models")"
jobs=(generic:txt generic:pdf deskjet:txt deskjet:pdf)
# Lite only has the drivers of CUPS itself.
[[ "${1:-}" == lite ]] || jobs+=(epson:pdf canon:pdf laserjet:pdf)
for job in "${jobs[@]}"; do
    model="${job%:*}" document="$work/document.${job#*:}"
    echo "driver $model: ${drivers[$model]:-none}"
    out="$work/$model.${job#*:}.out"
    socat -u TCP-LISTEN:9100,bind=127.0.0.1,reuseaddr OPEN:"$out",creat &
    printer=$!
    sleep 0.5
    if lpadmin -p "$model" -E -v socket://127.0.0.1:9100 -m "${drivers[$model]}" 2>/dev/null \
        && lp -d "$model" "$document"; then
        for _ in {1..40}; do [[ -z "$(lpstat -o "$model" 2>/dev/null)" ]] && break; sleep 0.5; done
    fi
    kill "$printer" 2>/dev/null || true
    # A job that failed in a filter still sends a few bytes.
    if [[ -s "$out" ]] && (( $(stat -c %s "$out") > 300 )); then
        printf 'ok   prints %s (%s bytes)\n' "$job" "$(stat -c %s "$out")"
    else
        printf 'FAIL prints %s\n' "$job" >&2; failed=1
        lpstat -p "$model" || true
        grep -E '^E |\[Job [0-9]+\].*(rror|not found|No such|topped|Permission|nable)' /var/log/cups/error_log | tail -n 20 || true
        cancel -a "$model" 2>/dev/null || true
    fi
done
kill "$server" 2>/dev/null || true
rm -rf -- "$work"
exit "$failed"
