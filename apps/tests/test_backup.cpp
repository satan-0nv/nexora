#include "backup/plan.hpp"

#include <algorithm>
#include <ctime>
#include <iostream>
#include <string>

using namespace nexora::backup;
using nexora::Json;

static int failed = 0;

static void check(const std::string &name, bool good)
{
    std::cout << (good ? "ok   " : "FAIL ") << name << '\n';
    failed += !good;
}

// A laptop: NEXORA encrypted on the first disk, Windows on the second, a big disk
// for data, a USB drive that is open, a stick, the installer, and an SD card.
static const char *const laptop = R"({"blockdevices": [
 {"path":"/dev/nvme0n1","type":"disk","size":512110190592,"rm":false,"hotplug":false,"tran":"nvme","model":"Samsung SSD 980","fstype":null,"mountpoints":[null],"children":[
   {"path":"/dev/nvme0n1p1","fstype":"vfat","uuid":"AAAA-0001","label":"BOOT","size":1073741824,"parttype":"c12a7328-f81f-11d2-ba4b-00a0c93ec93b","mountpoints":["/boot"]},
   {"path":"/dev/nvme0n1p2","fstype":"crypto_LUKS","uuid":"l","size":400000000000,"mountpoints":[null],"children":[
     {"path":"/dev/mapper/nexora-root","fstype":"ext4","uuid":"r","size":400000000000,"mountpoints":["/"]}]},
   {"path":"/dev/nvme0n1p3","fstype":"ext4","uuid":"same-disk","label":"Donnees","size":90000000000,"mountpoints":[null]}]},
 {"path":"/dev/sda","type":"disk","size":256060514304,"rm":false,"hotplug":false,"tran":"sata","model":"KINGSTON SA400","fstype":null,"mountpoints":[null],"children":[
   {"path":"/dev/sda1","fstype":"vfat","uuid":"AAAA-0002","label":null,"size":104857600,"parttype":"c12a7328-f81f-11d2-ba4b-00a0c93ec93b","mountpoints":[null]},
   {"path":"/dev/sda2","fstype":null,"uuid":null,"size":16777216,"parttype":"e3c9e316-0b5c-4db8-817d-f92df00215ae","mountpoints":[null]},
   {"path":"/dev/sda3","fstype":"ntfs","uuid":"01D9","label":"Windows","size":250000000000,"parttype":"ebd0a0a2-b9e5-4433-87c0-68b6b72699c7","mountpoints":[null]},
   {"path":"/dev/sda4","fstype":"ntfs","uuid":"01DA","label":"Recuperation","size":5000000000,"parttype":"de94bba4-06d1-4d40-a16a-bfd50179d6ac","mountpoints":[null]}]},
 {"path":"/dev/sdb","type":"disk","size":2000398934016,"rm":false,"hotplug":true,"tran":"usb","model":"Elements 25A2   ","fstype":null,"mountpoints":[null],"children":[
   {"path":"/dev/sdb1","fstype":"exfat","uuid":"1234-ABCD","label":"Elements","size":2000396288000,"fsavail":1500000000000,"mountpoints":["/run/media/sam/Elements"]}]},
 {"path":"/dev/sdc","type":"disk","size":31000000000,"rm":true,"hotplug":true,"tran":"usb","model":"DataTraveler","fstype":"vfat","uuid":"BBBB-0001","label":null,"mountpoints":[null]},
 {"path":"/dev/sdd","type":"disk","size":8000000000,"rm":true,"hotplug":true,"tran":"usb","model":"Cle","fstype":"iso9660","uuid":"2026","label":"NEXORA_202612","mountpoints":[null]},
 {"path":"/dev/mmcblk0","type":"disk","size":64000000000,"rm":true,"ro":true,"tran":"mmc","model":null,"fstype":"exfat","uuid":"CCCC","label":"Photo","mountpoints":[null]},
 {"path":"/dev/sr0","type":"rom","size":1073741312,"fstype":null,"mountpoints":[null]}]})";

int main()
{
    const auto drives = read_drives(Json::read(laptop), "/home/sam");
    const auto has = [&](const std::string &uuid) { return std::any_of(drives.begin(), drives.end(), [&](const Drive &drive) { return drive.uuid == uuid; }); };
    check("the USB drives come first", drives.size() == 3 && drives[0].uuid == "1234-ABCD" && drives[1].uuid == "BBBB-0001" && drives[2].uuid == "01D9");
    check("where it is open, and what is left on it", drives.at(0).place == "/run/media/sam/Elements" && drives.at(0).free == 1500000000000 && drives.at(0).label == "Elements" && drives.at(0).removable);
    check("a stick without a name takes the one of its maker", drives.at(1).label == "DataTraveler" && drives.at(1).free == -1);
    check("nothing on the disk of the system, even another part of it", !has("same-disk") && !has("r") && !has("l") && !has("AAAA-0001"));
    check("no part that Windows or the firmware keeps", !has("AAAA-0002") && !has("01DA"));
    check("not the installer, not a card that is protected", !has("2026") && !has("CCCC"));
    check("a second disk that holds the home folder is left out", read_drives(Json::read(laptop), "/run/media/sam/Elements/home").size() == 2);
    check("nothing plugged in", read_drives(Json::read(R"({"blockdevices":[]})"), "/home/sam").empty() && read_drives(Json::read("{}"), "/home/sam").empty());

    Settings settings;
    settings.uuid = "1234-ABCD";
    settings.label = "Disque\tde\\sam";
    settings.folder = folder_of("PC-Salon", "sam");
    settings.secret = settings.automatic = true;
    settings.keep = {"/home/sam", "/srv/photos = 2026"};
    settings.leave = {"/home/sam/ligne\nnouvelle"};
    const Settings again = read_settings(write_settings(settings));
    check("the settings come back as they were", again.uuid == settings.uuid && again.label == settings.label && again.folder == "NEXORA-Sauvegarde/pc-salon-sam" && again.secret && again.automatic && again.keep == settings.keep && again.leave == settings.leave);
    check("a folder out of the drive is refused", read_settings("drive=A\nfolder=../../etc\n").uuid.empty() && read_settings("drive=A\nfolder=/etc\n").uuid.empty() && read_settings("drive=A\n").uuid.empty());
    check("a broken line does not matter", read_settings("rubbish\ndrive=A\nfolder=b\nkeep=\nkeep=relative\n").keep.empty());
    check("letters that Windows refuses", folder_of("a:b", "c d") == "NEXORA-Sauvegarde/a_b-c_d");

    Last last;
    last.when = 1766600000; last.files = 1200; last.bytes = 5000000000; last.added = 42; last.skipped = 2; last.problem = "Le disque\nest plein";
    const Last read = read_last(write_last(last));
    check("the last time comes back too", read.when == last.when && read.files == 1200 && read.bytes == 5000000000 && read.added == 42 && read.skipped == 2 && read.problem == last.problem);
    check("nothing yet", read_last("").when == 0 && read_last("when=-5\nfiles=x\n").when == 0);

    Step step;
    check("the progress of a backup", read_step(Json::read(R"({"message_type":"status","percent_done":0.4267,"total_files":200,"files_done":80,"total_bytes":9000000000,"bytes_done":3840000000})"), step)
        && step.percent == 42 && step.files == 80 && step.all_files == 200 && step.bytes == 3840000000 && step.all_bytes == 9000000000);
    check("never 100 % before the end", read_step(Json::read(R"({"message_type":"status","percent_done":1,"total_files":2,"files_restored":2})"), step) && step.percent == 99 && step.files == 2);
    check("another line is not a progress", !read_step(Json::read(R"({"message_type":"summary","files_new":3})"), step));

    const auto out = left_out("/home/s[a]m", {"/home/s[a]m/Jeux*"});
    check("caches, the bin and the games are left out", std::find(out.begin(), out.end(), "/home/s\\[a]m/.cache") != out.end() && std::find(out.begin(), out.end(), "/home/s\\[a]m/.local/share/Steam/steamapps/common") != out.end());
    check("the saved games are not", std::none_of(out.begin(), out.end(), [](const std::string &path) { return path.find("compatdata") != std::string::npos || path.find("userdata") != std::string::npos; }));
    check("a star in a name is only a star", out.back() == "/home/s\\[a]m/Jeux\\*" && literal("a?b\\c") == "a\\?b\\\\c");
    check("the name of the drive for systemd", unit_of("1234-ABCD") == "dev-disk-by\\x2duuid-1234\\x2dABCD.device" && unit_of("a b") == "dev-disk-by\\x2duuid-a\\x20b.device");

    check("a full drive", explain(1, "Fatal: unable to save snapshot: write /x: no space left on device").rfind("Le disque est plein", 0) == 0);
    check("a drive that was pulled out", explain(1, "read /x: input/output error").find("intactes") != std::string::npos);
    check("a wrong password, by number or by words", explain(12, "") == explain(1, "Fatal: wrong password or no key found"));
    check("another reason is given as it is", explain(1, "a\nFatal: strange thing\n\n") == "La sauvegarde a échoué : strange thing" && explain(1, "") == "La sauvegarde a échoué.");

    check("sizes", size_text(0) == "0 octets" && size_text(999) == "999 octets" && size_text(1500) == "1,5 Ko" && size_text(2000398934016) == "2 To" && size_text(48200000000) == "48,2 Go" && size_text(999700) == "1 Mo" && size_text(120000000) == "120 Mo");
    std::tm noon {};
    noon.tm_year = 126; noon.tm_mon = 11; noon.tm_mday = 25; noon.tm_hour = 12; noon.tm_min = 5; noon.tm_isdst = -1;
    const long long now = std::mktime(&noon), hour = 3600;
    check("moments", when_text(now, now) == "aujourd'hui à 12:05" && when_text(now - 13 * hour, now) == "hier à 23:05" && when_text(now - 20 * 24 * hour, now) == "il y a 20 jours"
        && when_text(now - 60 * 24 * hour, now) == "le 26/10/2026" && when_text(0, now) == "jamais");
    check("any name on one line", unescape(escape("a\tb\nc\\n\r")) == "a\tb\nc\\n\r" && escape("a\nb").find('\n') == std::string::npos && unescape("fin\\") == "fin\\");
    return failed != 0;
}
