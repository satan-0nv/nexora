// NEXORA layout with a top bar and a dock (Plasma 6 desktop scripting).
//   top     NEXORA menu, workspaces .... clock .... CPU, memory, tray
//   bottom  floating dock, sized to its content and centered
// Chosen in System Settings > Global Theme, with "Desktop layout" ticked.

// The tray keeps its applets in its own settings, and the battery hides its
// percentage until it is told otherwise.
function showBatteryCharge(tray) {
    try {
        tray.currentConfigGroup = ["Applets"];
        var ids = tray.configGroups;
        for (var i = 0; i < ids.length; i++) {
            tray.currentConfigGroup = ["Applets", String(ids[i])];
            if (String(tray.readConfig("plugin")) !== "org.kde.plasma.battery") continue;
            tray.currentConfigGroup = ["Applets", String(ids[i]), "Configuration", "General"];
            tray.writeConfig("showPercentage", true);
        }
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
