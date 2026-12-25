# Runs inside the machine of backup.sh, as root.
subject=backup shots=/var/shots
mkdir -p $shots; : >/tmp/checks.log
check() {
    local begin=$SECONDS
    if (eval "$2") >/tmp/check.log 2>&1; then echo "ok   $subject: $1 ($((SECONDS - begin)) s)"
    else echo "FAIL $subject: $1" | tee -a /tmp/checks.log; tail -n 8 /tmp/check.log | cut -c1-300; fi
}
until_true() { local end=$((SECONDS + $1)); while (( SECONDS < end )); do eval "$2" && return; sleep 0.3; done; return 1; }
# Inside the session of sam, like a program of the menu: this is what udisks looks at.
sam() {
    systemd-run --machine=sam@.host --user --quiet --pipe --wait --collect --setenv=DISPLAY=:9 --setenv=LANG=C.UTF-8 --setenv=XDG_CURRENT_DESKTOP=XFCE \
        --setenv=GTK_THEME=Adwaita:dark --setenv=PYTHONDONTWRITEBYTECODE=1 --setenv=WAIT="${WAIT:-12}" "$@"
}
backup() { sam nexora-backup "$@"; }
value() { backup --plain status | sed -n "s/^$1=//p"; }
ui() { sam python /opt/ui.py nexora-backup-center "$@"; }
sees() { until_true "${2:-20}" "ui read | grep -F -- \"$1\""; }
shot() { import -display :9 -window root "$shots/$1.png"; }
drive=/run/media/sam/ELEMENTS
plug() { echo "PLUG $1"; }
pull() { echo "PULL $1"; }
said() { grep -F -- "$1" /home/sam/bubbles; }
older() { sam sed -i "s/^when=.*/when=$(( $(date +%s) - $1 ))/" /home/sam/.local/state/nexora/backup; }

until_true 30 '[[ -S /run/user/1000/bus ]]' || echo "FAIL $subject: sam has no session"
loginctl list-sessions --no-legend | sed 's/^/     /'
Xvfb :9 -noreset -screen 0 1000x760x24 -nolisten tcp >/dev/null 2>&1 & sleep 1.5

echo "--- some documents"
cd /home/sam || exit 1
mkdir -p Documents/Factures "Documents/Été 2026" Images .cache/big .local/share/Trash/files Jeux .mozilla/firefox/profil
for i in $(seq 200); do echo "facture $i mot-tres-secret-$i" >"Documents/Factures/facture $i.txt"; done
head -c 60M /dev/urandom >Images/film.mp4; head -c 20M /dev/urandom >.cache/big/cache.bin; head -c 5M /dev/urandom >.local/share/Trash/files/jete; head -c 5M /dev/urandom >Jeux/jeu.bin
echo "réglages" >.mozilla/firefox/profil/prefs.js
printf 'étoile' >'Documents/a*b[1]?.txt'; printf 'ligne' >$'Documents/deux\nlignes.txt'; printf 'vieux' >$'Documents/accent \xe9.txt'; printf 'long' >'Documents/  espaces  .txt'
ln -s Factures Documents/lien; chmod 600 "Documents/Factures/facture 7.txt"; touch -d '2020-02-03 04:05:06' "Documents/Factures/facture 8.txt"
chown -R sam: /home/sam
sam touch /home/sam/bubbles
sam python /opt/notifications.py /home/sam/bubbles >/tmp/bubbles.log 2>&1 &

echo "--- nothing plugged in"
check 'no drive: the disk of the system is not proposed' '[[ -z "$(backup --plain drives)" ]]'
check 'not configured: it says how to begin' 'backup run; [[ $? == 3 ]]'
check 'never as administrator' '! nexora-backup status'
sam nexora-backup-center >/tmp/gui.log 2>&1 & sleep 4
check 'window: it says what is at stake' 'sees "Aucune sauvegarde" && sees "Aucun disque externe"'
shot 1-nothing

echo "--- a drive is plugged in"
plug elements
check 'window: the drive appears by itself' 'sees ELEMENTS 25'
backup drives | sed 's/^/     /'
check 'window: a password that is too short is refused' 'ui press "Utiliser… ELEMENTS" && ui type "Mot de passe" court && ui press "Utiliser ce disque" && sees "au moins 8"'
check 'window: two different ones too' 'ui type "Mot de passe" "phrase de sam 42" && ui type "Le même encore une fois" "phrase de sam 43" && ui press "Utiliser ce disque" && sees "ne sont pas pareils"'
shot 2-password
check 'window: the first backup starts at once, and ends' 'ui type "Le même encore une fois" "phrase de sam 42" && ui press "Utiliser ce disque" && sees "Tes documents sont sauvegardés" 60'
sleep 1; shot 3-saved
check 'the result is written down' '[[ "$(value files)" -ge 209 && "$(value problem)" == "" && "$(value skipped)" == 0 ]]'
backup status | sed 's/^/     /'
check 'what is on the drive cannot be read' 'mountpoint -q $drive || sam udisksctl mount -b /dev/sda; [[ -d $drive/NEXORA-Sauvegarde ]] && ! grep -raq -e mot-tres-secret -e facture -e Factures $drive/NEXORA-Sauvegarde'
check 'the password is only for sam' '[[ "$(stat -c "%a %U" /home/sam/.config/nexora/backup.key)" == "600 sam" ]] && ! ps aux | grep "[p]hrase de sam" && ! grep -r "phrase de sam" /home/sam/.config/systemd /home/sam/.local/state /home/sam/.config/nexora/backup.conf'

echo "--- the next ones, and finding things again"
rm -f "Documents/Factures/facture 9.txt"; echo "changé" >"Documents/Factures/facture 10.txt"
check 'the second one only copies what changed' 'backup run && [[ "$(value added)" -lt 2000000 ]]'
mapfile -t ids < <(backup --plain versions | cut -f1); old="${ids[-1]}"
check 'two versions' '[[ ${#ids[@]} == 2 ]]'
check 'caches, bin: left out. Settings of programs: kept' 'list="$(backup files $old /home/sam)"; echo "$list"; ! grep -qx ".cache/" <<<"$list" && grep -qx ".mozilla/" <<<"$list" && ! backup files $old /home/sam/.local/share | grep Trash'
check 'a deleted file comes back, the same' 'where="$(backup --plain restore $old "/home/sam/Documents/Factures/facture 9.txt" | sed -n "s/^done\t//p")"; echo "$where"; [[ "$(cat "$where/facture 9.txt")" == "facture 9 mot-tres-secret-9" && "$(stat -c %U "$where/facture 9.txt")" == sam ]]'
check 'nothing was written over' '[[ "$(cat "Documents/Factures/facture 10.txt")" == changé && ! -e "Documents/Factures/facture 9.txt" ]]'
new="${ids[0]}"
check 'a whole folder comes back, strange names, dates and rights included' 'backup restore $new /home/sam/Documents /home/sam/essai && diff -r --no-dereference Documents essai/Documents && [[ "$(stat -c "%a %Y" "essai/Documents/Factures/facture 7.txt")" == 600* && "$(stat -c %Y "essai/Documents/Factures/facture 8.txt")" == "$(stat -c %Y "Documents/Factures/facture 8.txt")" ]]'
for name in 'a*b[1]?.txt' $'deux\nlignes.txt' '  espaces  .txt'; do check "one strange name alone: $(printf %q "$name")" 'sam nexora-backup restore $new "/home/sam/Documents/$name" "/home/sam/seul" && cmp "Documents/$name" "seul/$name"; result=$?; rm -rf seul; exit $result'; done
check 'the same place twice: a second folder' 'backup restore $new /home/sam/Images /home/sam/essai && backup restore $new /home/sam/Images /home/sam/essai && cmp essai/Images/film.mp4 "essai (2)/Images/film.mp4"'
check 'the whole backup at once' 'backup restore $new / /home/sam/tout && diff -r --no-dereference Documents tout/home/sam/Documents'
rm -rf essai "essai (2)" tout Restaur*
check 'something that is not there is said' 'backup restore $new /home/sam/rien; [[ $? == 1 ]]'
check 'a wrong version is refused' 'backup files "--help" /home; [[ $? == 2 ]]'
check 'window: the versions, then inside a folder' 'ui press "Retrouver des fichiers…" && sees Documents && ui press Documents && sees Factures && ui press Factures && sees "facture 10.txt"'
shot 4-files
check 'window: a double click puts a file back' 'ui press "facture 10.txt" && sees "Remis dans" && ls -d /home/sam/Restaur* && [[ "$(cat /home/sam/Restaur*/"facture 10.txt")" == changé ]]'
ui press Retour
check 'reads the backup again: good' 'backup check'
check 'folders: one more left out' 'backup folder ignore /home/sam/Jeux && backup run && ! backup files "$(backup --plain versions | head -n 1 | cut -f1)" /home/sam | grep -x Jeux/'
check 'folders: never none at all' '! backup folder remove /home/sam && ! backup folder add relatif'

echo "--- by itself, when the drive is plugged in"
sam udisksctl unmount -b /dev/sda >/dev/null 2>&1; pull elements
check 'pulled out: it is known' 'until_true 15 "[[ \"\$(value here)\" == 0 ]]"; backup run; [[ $? == 4 ]]'
older 100000; echo nouveau >Documents/nouveau.txt; chown sam: Documents/nouveau.txt; : >/home/sam/bubbles
plug elements
check 'plugged in: it starts and ends alone' 'until_true 40 "said \"Sauvegarde terminée\""'
check 'and the drive can be pulled out at once' 'said "Tu peux débrancher" && ! mountpoint -q $drive'
check 'the new file is in it' 'backup files "$(backup --plain versions | head -n 1 | cut -f1)" /home/sam/Documents | grep nouveau.txt'
sam udisksctl unmount -b /dev/sda >/dev/null 2>&1; pull elements; sleep 2; : >/home/sam/bubbles; before="$(value when)"; plug elements; sleep 6
check 'plugged in again a minute later: it does not start over' '[[ "$(value when)" == "$before" && ! -s /home/sam/bubbles ]]'
check 'the clock too, for a drive that stays' 'sam systemctl --user list-timers --all | grep nexora-backup'
older 100000
check 'started by the clock: without a word' 'sam systemd-run --user --wait --collect --setenv=TRIGGER_UNIT=nexora-backup.timer nexora-backup run --auto && [[ "$(value when)" -gt "$before" && ! -s /home/sam/bubbles ]]'
older 1800000
check 'too long ago: a word at the next login' 'backup remind && said "20 jours"'
check 'window: it says so as well' 'sees "Ta sauvegarde est ancienne"'
shot 5-late

echo "--- accidents"
backup run >/dev/null; head -c 150M /dev/urandom >Images/gros.mp4; chown sam: Images/gros.mp4; count="$(backup --plain versions | wc -l)"
check 'killed in the middle: the versions are intact, and it starts again' 'sam nexora-backup run & sleep 1.2; pkill -9 -x restic; wait; backup check && [[ "$(backup --plain versions | wc -l)" == "$count" ]] && backup run'
head -c 250M /dev/urandom >Images/gros2.mp4; chown sam: Images/gros2.mp4
sam nexora-backup run >/tmp/pulled.log 2>&1 & running=$!; sleep 1.5; pull elements; wait $running; echo "     pulled out in the middle: code $?, $(tr '\n' ' ' </tmp/pulled.log | cut -c1-200)"
check 'pulled out in the middle: it is said in words' 'grep -E "ne répond plus|pas branché|échoué" /tmp/pulled.log'
sam udisksctl unmount -f -b /dev/sda >/dev/null 2>&1; umount -l $drive 2>/dev/null; sleep 2; plug elements; until_true 15 '[[ "$(value here)" == 1 ]]'; sleep 4
check 'plugged in again: the old versions are all there' 'backup check && [[ "$(backup --plain versions | wc -l)" -ge "$count" ]] && backup run'
until_true 10 'mountpoint -q $drive' || sam udisksctl mount -b "$(lsblk -rno PATH,LABEL | awk '/ELEMENTS/ { print $1 }')" >/dev/null
sam sh -c "head -c 2G /dev/zero >$drive/plein" 2>/dev/null; head -c 40M /dev/urandom >Images/encore.mp4; chown sam: Images/encore.mp4
check 'a full drive: it is said' 'backup run; backup status | grep "Le disque est plein"'
rm -f $drive/plein
check 'with some room again, it works' 'backup run && [[ -z "$(value problem)" ]]'

echo "--- on another PC"
check 'the wrong password is refused, and the settings stay' 'uuid="$(value drive)"; echo faux-mot-de-passe | sam nexora-backup setup "$uuid" --join "NEXORA-Sauvegarde/$(uname -n | tr A-Z a-z)-sam"; [[ $? == 5 ]] && backup run'
uuid="$(value drive)" folder="$(value folder)"
check 'no longer used: the drive keeps everything' 'backup forget && [[ ! -e .config/nexora/backup.key && -z "$(value drive)" ]] && [[ -z "$(ls .config/systemd/user/*.wants 2>/dev/null)" ]]'
check 'opened again with its password' 'echo "phrase de sam 42" | sam nexora-backup setup "$uuid" --join "$folder" && [[ "$(backup --plain versions | wc -l)" -ge "$count" ]] && backup restore latest-is-not-an-id /home; [[ $? == 2 ]]'
pack="$(find $drive/NEXORA-Sauvegarde -path '*/data/*' -type f -size +1M | head -n 1)"
printf 'abime' | dd of="$pack" bs=1 seek=5000 conv=notrunc 2>/dev/null
check 'a damaged backup is told' 'backup check; code=$?; [[ $code == 1 ]] && ! backup check 2>&1 | grep "bon état"'

echo "--- a drive that comes from Windows, without a password"
plug windows
check 'NTFS: ready' 'until_true 20 "backup drives | grep \"Mes photos\"" && uuid="$(backup --plain drives | awk -F"\t" "/Mes photos/ { print \$1 }")" && echo | sam nexora-backup setup "$uuid"'
check 'NTFS: saved, read again, and put back' 'backup run && backup check && backup restore "$(backup --plain versions | cut -f1)" /home/sam/Documents /home/sam/ntfs && diff -r --no-dereference Documents ntfs/Documents'
check 'NTFS: no password, and none is left behind' '[[ "$(value password)" == 0 && ! -e .config/nexora/backup.key ]]'
check 'only one drive starts it' '[[ "$(ls -d .config/systemd/user/dev-disk-by*.wants | wc -l)" == 1 ]]'
# GTK asks its closed windows how many children they have when a screen reader is there.
check 'no error in the window' '! grep -iE "critical|segfault|warning" /tmp/gui.log | grep -vE "Atk-CRITICAL|g_object_unref|gtk_container_forall" | grep .'
journalctl -b -p warning --no-pager 2>/dev/null | grep -iE "nexora|restic" | cut -c1-200 | tail -n 5
echo "END backup"
