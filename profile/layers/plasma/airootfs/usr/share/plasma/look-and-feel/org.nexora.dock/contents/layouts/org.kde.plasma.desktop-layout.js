// NEXORA layout with a top bar and a dock (Plasma 6 desktop scripting).
//   top     NEXORA menu, workspaces .... clock .... CPU, memory, tray
//   bottom  floating dock, sized to its content and centered
// Chosen in System Settings > Global Theme, with "Desktop layout" ticked.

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

// Top bar
var topBar = new Panel;
topBar.location = "top";
topBar.height = 2 * Math.ceil(gridUnit * 1.6 / 2);
topBar.floating = false;
topBar.opacity = "translucent";

var menu = topBar.addWidget("org.kde.plasma.kickoff");
menu.currentConfigGroup = ["General"];
menu.writeConfig("icon", "nexora-logo");

topBar.addWidget("org.kde.plasma.pager");
topBar.addWidget("org.kde.plasma.panelspacer");
var clock = topBar.addWidget("org.kde.plasma.digitalclock");
clock.currentConfigGroup = ["Appearance"];
clock.writeConfig("showDate", true);
clock.writeConfig("dateDisplayFormat", "BesideTime");
topBar.addWidget("org.kde.plasma.panelspacer");
topBar.addWidget("org.kde.plasma.systemmonitor.cpu");
topBar.addWidget("org.kde.plasma.systemmonitor.memory");
showBatteryCharge(topBar.addWidget("org.kde.plasma.systemtray"));

// Floating dock
var dock = new Panel;
dock.location = "bottom";
dock.height = 2 * Math.ceil(gridUnit * 3.2 / 2);
dock.lengthMode = "fit";
dock.alignment = "center";
dock.floating = true;
dock.hiding = "dodgewindows";
dock.opacity = "translucent";

var tasks = dock.addWidget("org.kde.plasma.icontasks");
tasks.currentConfigGroup = ["General"];
tasks.writeConfig("launchers", [
    "applications:org.kde.dolphin.desktop",
    "applications:firefox.desktop",
    "applications:org.kde.konsole.desktop",
    "applications:org.kde.kate.desktop",
    "applications:libreoffice-startcenter.desktop",
    "applications:org.kde.plasma-systemmonitor.desktop",
    "applications:org.nexora.settings.desktop"
]);
dock.addWidget("org.kde.plasma.marginsseparator");
dock.addWidget("org.kde.plasma.trash");
