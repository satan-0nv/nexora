#include "snapshots/plan.hpp"

#include <iostream>

using namespace nexora::snapshots;

static int failed = 0;

static void check(const std::string &name, bool good)
{
    std::cout << (good ? "ok   " : "FAIL ") << name << '\n';
    failed += !good;
}

static bool has(const std::string &text, const std::string &part) { return text.find(part) != std::string::npos; }

// What grub-mkconfig writes on an encrypted NEXORA with two kernels.
static const char *const grub = R"(### BEGIN /etc/grub.d/10_linux ###
menuentry 'NEXORA Linux' --class nexora --class gnu-linux --class gnu --class os $menuentry_id_option 'gnulinux-simple-0a1b' {
	load_video
	set gfxpayload=keep
	insmod gzio
	insmod part_gpt
	insmod fat
	search --no-floppy --fs-uuid --set=root 1234-ABCD
	echo	'Loading Linux linux ...'
	linux	/vmlinuz-linux root=/dev/mapper/nexora-root rw rootflags=subvol=@ rd.luks.name=77-88=nexora-root  loglevel=3 quiet splash
	echo	'Loading initial ramdisk ...'
	initrd	/amd-ucode.img /initramfs-linux.img
}
submenu 'Advanced options for NEXORA Linux' $menuentry_id_option 'gnulinux-advanced-0a1b' {
	menuentry 'NEXORA Linux, with Linux linux-lts' --class nexora {
		linux	/vmlinuz-linux-lts root=/dev/mapper/nexora-root rw rootflags=subvol=@ quiet
		initrd	/initramfs-linux-lts.img
	}
}
)";

int main()
{
    const Entry daily = daily_entry(grub);
    check("the daily entry: its kernel and its images", daily.kernel == "/vmlinuz-linux" && daily.images == std::vector<std::string> {"/amd-ucode.img", "/initramfs-linux.img"});
    check("the other kernel is not taken for it", daily_entry("menuentry 'x' {\n linux /vmlinuz-linux-lts root=/dev/sda2\n}\n").found() == false);
    check("the last kernel first: the daily one is still found",
          daily_entry("menuentry 'x' {\n linux /vmlinuz-linux-lts a\n}\nsubmenu 'y' {\n menuentry 'z' {\n linux /vmlinuz-linux b\n initrd /i\n }\n}\n").kernel == "/vmlinuz-linux");
    check("no menu, a broken one: nothing", !daily_entry("").found() && !daily_entry("menuentry 'x' {\n linux").found() && !daily_entry("}\n}\nlinux /vmlinuz-linux\n").found());

    const std::vector<std::string> copies = {"/nexora/aa/vmlinuz-linux", "/nexora/bb/amd-ucode.img", "/nexora/cc/initramfs-linux.img"};
    const auto lines = entry_for(daily, "@snapshots/20261225-001530/trial", "20261225-001530", copies);
    std::string text;
    for (const auto &line : lines) text += line + "\n";
    check("a state starts its own kernel", has(text, "linux /nexora/aa/vmlinuz-linux root=/dev/mapper/nexora-root rw") && has(text, "initrd /nexora/bb/amd-ucode.img /nexora/cc/initramfs-linux.img"));
    check("on its own copy of the system", has(text, "rootflags=subvol=@snapshots/20261225-001530/trial nexora.state=20261225-001530") && !has(text, "subvol=@ "));
    check("with the disk password and the other options", has(text, "rd.luks.name=77-88=nexora-root") && has(text, "quiet splash") && has(text, "search --no-floppy --fs-uuid --set=root 1234-ABCD"));
    Entry again = daily;
    again.lines = lines;
    const auto twice = entry_for(again, "@snapshots/20270101-000000/trial", "20270101-000000", copies);
    check("made again from a state: one volume, one mark", has(twice[6], "subvol=@snapshots/20270101-000000/trial nexora.state=20270101-000000") && !has(twice[6], "20261225"));
    check("a missing copy: no entry rather than a wrong one", entry_for(daily, "@x", "1", {"/a"}).empty() && entry_for({}, "@x", "1", {"/a"}).empty());

    State state;
    state.id = "20261225-001530"; state.why = "avant d'installer gimp"; state.when = 1766000000; state.kernel = "7.3.10-arch1-1"; state.tried = true; state.automatic = false;
    state.entry = lines; state.files = {"aa/vmlinuz-linux", "bb/amd-ucode.img"};
    const State back = read_about(write_about(state));
    check("written and read again: the same", back.id == state.id && back.why == state.why && back.when == state.when && back.kernel == state.kernel && back.tried && !back.automatic
          && back.entry == state.entry && back.files == state.files);
    State odd = state;
    odd.why = "un\nid=../../etc";
    check("a reason cannot add a line", read_about(write_about(odd)).id == state.id);
    check("a name is a date, nothing else", valid("20261225-001530") && !valid("../../../../etc") && !valid("20261225-00153a") && !valid("20261225_001530") && !valid("") && valid(id_of(1766000000)));

    State other = state;
    other.id = "20261226-101010"; other.why = "avant la mise à jour de 12 logiciels";
    State silent = state;
    silent.id = "20261227-000000"; silent.entry.clear();
    const std::string file = menu({state, silent, other});
    check("the menu: the newest first", file.find("nexora-state-20261226") < file.find("nexora-state-20261225") && has(file, "submenu 'Revenir en arrière'"));
    check("without what cannot start", !has(file, "20261227"));
    check("an apostrophe does not end a name", has(file, "avant d\u2019installer gimp'") && !has(file, "d'installer"));
    int braces = 0;
    for (const char letter : file) braces += letter == '{' ? 1 : letter == '}' ? -1 : 0;
    check("every brace is closed", braces == 0 && menu({}).empty() && menu({silent}).empty());

    check("why: one, new", reason({"gimp"}, {"bash"}) == "avant d'installer gimp");
    check("why: one, already there", reason({"bash"}, {"bash"}) == "avant de changer bash");
    check("why: several, new", reason({"gimp", "babl", "gegl"}, {"bash"}) == "avant d'installer gimp et 2 autres" && reason({"a", "b"}, {}) == "avant d'installer a et 1 autre");
    check("why: an update", reason({"linux", "bash", "new"}, {"bash", "linux"}) == "avant la mise à jour de 3 logiciels" && reason({}, {}) == "avant un changement de logiciels");

    std::vector<State> many;
    for (int i = 1; i <= 7; i++) { State one; one.id = "2026010" + std::to_string(i) + "-000000"; one.automatic = i != 2; many.push_back(one); }
    check("the oldest leave, not those that somebody made", outdated(many, 4) == std::vector<std::string> {"20260101-000000", "20260103-000000"});
    check("the last one never leaves", outdated(many, 0).size() == 5 && outdated({many[0]}, 0).empty());
    check("the name of a volume", volume_name("/@") == "@" && volume_name("/@snapshots/x/trial") == "@snapshots/x/trial" && volume_name("/").empty());

    std::cout << (failed ? "FAILED\n" : "all good\n");
    return failed != 0;
}
