// NEXORA Full default layout (Plasma 6 desktop scripting), organised like
// Linux Mint: one bottom taskbar.
//   left   NEXORA menu, pinned apps and open windows
//   right  CPU, memory, tray, clock, show the desktop
// Plasma runs this once, when a user has no panel configuration yet. The layout
// with a top bar and a dock is the "NEXORA Dock" global theme.

// The charge is written on the battery icon. The tray fills itself later and
// keeps an icon that is already there. Never worth losing the taskbar for it.
function showBatteryCharge(widget) {
    try {
        var tray = desktopById(widget.readConfig("SystrayContainmentId"));
        var found = tray.widgets("org.kde.plasma.battery");
        var battery = found.length ? found[0] : tray.addWidget("org.kde.plasma.battery");
        battery.currentConfigGroup = ["General"];
        battery.writeConfig("showPercentage", true);
    } catch (error) {
        print("NEXORA: no battery percentage: " + error);
    }
}

var desktopsArray = desktopsForActivity(currentActivity());
for (var j = 0; j < desktopsArray.length; j++) {
    var desktop = desktopsArray[j];
    desktop.wallpaperPlugin = "org.kde.image";
    desktop.currentConfigGroup = ["Wallpaper", "org.kde.image", "General"];
    desktop.writeConfig("Image", "file:///usr/share/backgrounds/nexora/nexora-green.jpg");
}

var bar = new Panel;
bar.location = "bottom";
bar.height = 2 * Math.ceil(gridUnit * 2.4 / 2);
bar.floating = false;
bar.opacity = "adaptive";

var menu = bar.addWidget("org.kde.plasma.kickoff");
menu.currentConfigGroup = ["General"];
menu.writeConfig("icon", "nexora-logo");

var tasks = bar.addWidget("org.kde.plasma.icontasks");
tasks.currentConfigGroup = ["General"];
tasks.writeConfig("launchers", [
    "applications:org.kde.dolphin.desktop",
    "applications:firefox.desktop",
    "applications:org.kde.konsole.desktop",
    "applications:org.kde.kate.desktop",
    "applications:libreoffice-startcenter.desktop",
    "applications:org.nexora.settings.desktop"
]);
bar.addWidget("org.kde.plasma.panelspacer");
bar.addWidget("org.kde.plasma.systemmonitor.cpu");
bar.addWidget("org.kde.plasma.systemmonitor.memory");
showBatteryCharge(bar.addWidget("org.kde.plasma.systemtray"));
var clock = bar.addWidget("org.kde.plasma.digitalclock");
clock.currentConfigGroup = ["Appearance"];
clock.writeConfig("showDate", true);
bar.addWidget("org.kde.plasma.showdesktop");
