// Boots a built playlet-lib.zip in the brs-engine Roku emulator and fails if it crashes, so a broken
// build never reaches the TVs (a sideloaded app that crashes stops in the debugger, which looks like a
// frozen screen). Also checks the compiled code for local variables that bsc swapped for a namespace
// function of the same name, the bug behind the 4.24.29 freeze.
//
// With --walk it then drives the app like a person with a remote (through the emulator's ECP
// server): every screen in the nav bar, into each one, opens an item, plays a video, then a seeded
// run of random presses. Any crash fails the check, and the log shows the screen and focus before it.
//
// Usage: node tools/boot-check.js [--lib dist/playlet-lib.zip] [--seconds 40] [--walk] [--presses 150]
//                                 [--seed 1] [--keep] [--emulator-only] [--fake-crash] [--kid-lock] [--guest]
// --fake-crash starts the app as if the last run had crashed (tests the crash report).
// npm run test:boot (startup only), npm run test:walk (startup + walkthrough)

const fs = require("fs");
const os = require("os");
const path = require("path");
const { spawn } = require("child_process");
const JSZip = require("jszip");

function parseArgs() {
    const args = { lib: "dist/playlet-lib.zip", seconds: 40, keep: false, emulatorOnly: false, walk: false, presses: 150, seed: 1 };
    const argv = process.argv.slice(2);
    for (let i = 0; i < argv.length; i++) {
        if (argv[i] === "--lib") args.lib = argv[++i];
        else if (argv[i] === "--seconds") args.seconds = parseInt(argv[++i], 10);
        else if (argv[i] === "--keep") args.keep = true;
        else if (argv[i] === "--emulator-only") args.emulatorOnly = true;
        else if (argv[i] === "--walk") args.walk = true;
        else if (argv[i] === "--fake-crash") args.fakeCrash = true;
        else if (argv[i] === "--kid-lock") args.kidLock = true;
        else if (argv[i] === "--guest") args.guest = true;
        else if (argv[i] === "--presses") args.presses = parseInt(argv[++i], 10);
        else if (argv[i] === "--seed") args.seed = parseInt(argv[++i], 10);
        else throw new Error(`Unknown argument ${argv[i]}`);
    }
    return args;
}

// What roAppManager.GetLastExitInfo() gives after a crash (--fake-crash): tests the crash report.
const FAKE_CRASH = `{
        exit_code: "EXIT_BRIGHTSCRIPT_CRASH"
        timestamp: "2026-12-21T02:40:00Z"
        mem_limit: 300000
        console_log: "Type Mismatch.: Provided arguments don't match doesExist's signature. (runtime error &h18) in pkg:/source/utils/Theme.brs(34)" + Chr(10) + "Backtrace:" + Chr(10) + "#3  Function theme_publish(scene As Object, preferences As Object) As Object" + Chr(10) + "   file/line: pkg:/source/utils/Theme.brs(34)" + Chr(10) + "#2  Function mainscenecontainerchanged() As Dynamic" + Chr(10) + "   file/line: pkg:/components/MainScene.brs(39)"
    }`;

// --kid-lock: Kid lock on with PIN 1234 (hashed as KidLock.Hash does), so videos need the PIN.
const KID_LOCK_PIN = "1234";
function kidLockCode(on) {
    const hash = require("crypto").createHash("sha256").update("playlet-kid-lock:" + KID_LOCK_PIN).digest("hex");
    const value = on ? `FormatJson({ pin: "${hash}" })` : "";
    return on
        ? `kidSection = CreateObject("roRegistrySection", "Playlet") : kidSection.Write("kid_lock", ${value}) : kidSection.Flush()`
        : `kidSection = CreateObject("roRegistrySection", "Playlet") : kidSection.Delete("kid_lock") : kidSection.Flush()`;
}

// Stands in for playlet-app's BootstrapScene: the globals it sets, then MainScene from the lib.
const TEST_SCENE = `<?xml version="1.0" encoding="utf-8" ?>
<component name="BootCheckScene" extends="Scene">
    <interface>
        <field id="exitChannel" type="bool" alwaysNotify="true" />
        <field id="launchArgs" type="assocarray" />
        <field id="inputArgs" type="assocarray" alwaysNotify="true" />
        <field id="playletLibLoadedUrl" type="assocarray" />
        <field id="libSceneCreated" type="bool" />
        <field id="systemLogEvent" type="assocarray" alwaysNotify="true" />
        <field id="enableSystemLogType" type="string" />
        <field id="lastExitInfo" type="assocarray" />
    </interface>
    <script type="text/brightscript"><![CDATA[
sub init()
    loadingIndicator = m.top.createChild("Group")
    loadingIndicator.addFields({ message: "" })
    m.global.addFields({ loadingIndicator: loadingIndicator })
    m.top.playletLibLoadedUrl = { type: "update-zip", link: "https://example.invalid/playlet-lib.zip" }
    __LAST_EXIT_INFO__
    __KID_LOCK__
    __GUEST_SETUP__
    m.top.findNode("MainSceneContainer").createChild("MainScene")
    m.top.libSceneCreated = true
    print "BOOT CHECK: MainScene created"
    m.lastState = ""
    m.stateTimer = m.top.createChild("Timer")
    m.stateTimer.duration = 0.5
    m.stateTimer.repeat = true
    m.stateTimer.observeField("fire", "ReportState")
    m.stateTimer.control = "start"
    m.top.observeField("exitChannel", "OnExitChannel")
    __KID_LOCK_TEST__
    __GUEST_TEST__
end sub

' --guest: with a (fake) signed-in owner, guest mode on must set the account aside, and off must bring it back.
sub GuestTestSetup()
    section = CreateObject("roRegistrySection", "Playlet")
    section.Delete("guest_mode")
    section.Write("search_history", FormatJson(["owner search"]))
    section.Write("user_profiles", FormatJson({ __version: 1, currentProfile: "v1:bootcheck", profiles: [{ id: "v1:bootcheck", type: "youtube", username: "Owner", serverUrl: "", accessToken: "x", refreshToken: "y", color: "#FF0000FF" }, { id: "v1:guestacct", type: "youtube", username: "Guests", serverUrl: "", accessToken: "x", refreshToken: "y", color: "#00FF00FF" }] }))
    ' the account guests use (Profile screen > Guest mode > Guest account)
    section.Write("guest_account", "v1:guestacct")
    ' the owner's bookmarks: hidden from guests, back after
    section.Delete("guest_bookmarks")
    section.Write("bookmarks", GuestTestBookmarks("Owner group"))
    section.Flush()
end sub

function GuestTestBookmarks(group as string) as string
    return FormatJson({ __version: 1, groups: [{ title: group, bookmarks: [{ id: "dQw4w9WgXcQ", feedSource: { apiType: "Invidious", endpoint: "video_info", pathParams: { id: "dQw4w9WgXcQ" } } }] }] })
end function

function GuestTestBookmarkGroups() as string
    content = m.top.findNode("BookmarksService").content
    names = []
    for i = 0 to content.getChildCount() - 1
        names.push(content.getChild(i).title)
    end for
    if names.count() = 0 then return "none"
    return names.join("+")
end function

' a guest watched and bookmarked something, then New guest: all of it must go, on the same guest account
sub GuestTestNewGuest()
    profiles = m.top.findNode("ProfilesService")
    registry = CreateObject("roRegistrySection", "Playlet")
    during = GuestTestBookmarkGroups()
    state = ParseJson(registry.Read("guest_mode"))
    state.watched = [{ id: "dQw4w9WgXcQ", title: "A guest video", author: "Someone", authorId: "UC1" }]
    registry.Write("guest_mode", FormatJson(state))
    registry.Write("guest_bookmarks", GuestTestBookmarks("Guest group"))
    registry.Flush()
    m.top.findNode("BookmarksService").callFunc("Reload", invalid)
    guestBookmarks = GuestTestBookmarkGroups()
    profiles.callFunc("NewGuest", invalid)
    state = ParseJson(registry.Read("guest_mode"))
    account = "none"
    if profiles.currentProfile <> invalid then account = profiles.currentProfile.username
    print "BOOT CHECK GUEST: new guest: bookmarks during=" + during + " guest=" + guestBookmarks + " after=" + GuestTestBookmarkGroups() + " watched=" + state.watched.count().toStr() + " guestBookmarksSaved=" + registry.Exists("guest_bookmarks").toStr() + " account=" + account
end sub

' the ids of Home's rows, e.g. "guest_trending_music,guest_trending_gaming,..."
function GuestTestHomeRows() as string
    home = invalid
    screens = m.top.findNode("AppScreens")
    if screens <> invalid
        for i = 0 to screens.getChildCount() - 1
            if screens.getChild(i).subtype() = "HomeScreen" then home = screens.getChild(i)
        end for
    end if
    if home = invalid then return "(no Home)"
    rows = home.findNode("rowList")
    if rows = invalid or type(rows.feeds) <> "roArray" then return "(no rows)"
    ids = []
    for each feed in rows.feeds
        ids.push(feed.id)
    end for
    chips = ""
    chipBar = home.findNode("chipBar")
    if chipBar <> invalid then chips = " chips=" + chipBar.hasChips.toStr()
    return ids.join(",") + chips
end function

sub GuestTestStart()
    profiles = m.top.findNode("ProfilesService")
    before = "none"
    if profiles.currentProfile <> invalid then before = profiles.currentProfile.username
    profiles.callFunc("StartGuestMode", invalid)
    during = "none"
    if profiles.currentProfile <> invalid then during = profiles.currentProfile.username
    card = profiles.content.getChild(0).findNode("GuestModeCard")
    registry = CreateObject("roRegistrySection", "Playlet")
    print "BOOT CHECK GUEST: on: before=" + before + " during=" + during + " guestMode=" + profiles.guestMode.toStr() + " card=" + Chr(34) + card.username + Chr(34) + " saved=" + registry.Exists("guest_mode").toStr()
    m.guestTimer = m.top.createChild("Timer")
    m.guestTimer.duration = 2
    m.guestTimer.observeField("fire", "GuestTestStop")
    m.guestTimer.control = "start"
end sub

sub GuestTestStop()
    profiles = m.top.findNode("ProfilesService")
    print "BOOT CHECK GUEST: home: " + GuestTestHomeRows()
    GuestTestNewGuest()
    profiles.callFunc("StopGuestMode", invalid)
    after = "none"
    if profiles.currentProfile <> invalid then after = profiles.currentProfile.username
    card = profiles.content.getChild(0).findNode("GuestModeCard")
    registry = CreateObject("roRegistrySection", "Playlet")
    print "BOOT CHECK GUEST: home after: " + GuestTestHomeRows()
    print "BOOT CHECK GUEST: off: after=" + after + " guestMode=" + profiles.guestMode.toStr() + " card=" + Chr(34) + card.username + Chr(34) + " saved=" + registry.Exists("guest_mode").toStr() + " bookmarks=" + GuestTestBookmarkGroups()
end sub

' --kid-lock: start a video (as a phone would), check the PIN is asked and no player opens, then give the PIN
' and check the video opens.
sub KidLockTestStart()
    video = CreateObject("roSGNode", "ContentNode")
    video.addFields({ videoId: "dQw4w9WgXcQ", title: "Kid lock test", type: "video" })
    m.top.findNode("VideoQueue").playVideo = video
    m.kidTimer = m.top.createChild("Timer")
    m.kidTimer.duration = 2
    m.kidTimer.observeField("fire", "KidLockTestPin")
    m.kidTimer.control = "start"
end sub

sub KidLockTestPin()
    container = m.top.findNode("VideoContainer")
    playerOpen = container <> invalid and container.getChildCount() > 0
    dialog = m.top.dialog
    title = ""
    if dialog <> invalid and dialog.hasField("title") then title = dialog.title
    print "BOOT CHECK KIDLOCK: before the PIN: player=" + playerOpen.toStr() + " dialog=" + Chr(34) + title + Chr(34)
    if dialog = invalid then return
    if dialog.hasField("pin")
        dialog.pin = "${KID_LOCK_PIN}"
    else if dialog.hasField("pinPad") and dialog.pinPad <> invalid
        dialog.pinPad.pin = "${KID_LOCK_PIN}"
    else if dialog.hasField("text")
        dialog.text = "${KID_LOCK_PIN}"
    end if
    dialog.buttonSelected = 0
    m.kidTimer.unobserveField("fire")
    m.kidTimer.observeField("fire", "KidLockTestAfter")
    m.kidTimer.control = "start"
end sub

sub KidLockTestAfter()
    container = m.top.findNode("VideoContainer")
    playerOpen = container <> invalid and container.getChildCount() > 0
    print "BOOT CHECK KIDLOCK: after the PIN: player=" + playerOpen.toStr()
    m.top.findNode("VideoQueue").closePlayer = true
end sub

' The real launcher closes the app here; the check keeps going.
sub OnExitChannel()
    print "BOOT CHECK: the app asked to exit (ignored, the walkthrough goes on)"
end sub

' Prints the open screen and the focus chain whenever they change, so a crash in the log comes
' with where the app was.
sub ReportState()
    screen = ""
    controller = m.top.findNode("AppController")
    if controller <> invalid and controller.stack <> invalid
        count = controller.stack.getChildCount()
        if count > 0
            top = controller.stack.getChild(count - 1)
            screen = top.subtype()
            if screen = "AppRoot"
                screens = top.findNode("AppScreens")
                if screens <> invalid
                    for i = 0 to screens.getChildCount() - 1
                        child = screens.getChild(i)
                        if child.visible then screen = child.subtype()
                    end for
                end if
            end if
        end if
    end if
    chain = []
    node = m.top
    dialogTitle = ""
    for depth = 0 to 12
        focused = node.focusedChild
        if focused = invalid or focused.isSameNode(node) then exit for
        name = focused.subtype()
        if Instr(1, name, "Dialog") > 0 and focused.hasField("title") and dialogTitle = ""
            dialogTitle = " dialog=" + Chr(34) + focused.title + Chr(34)
            if focused.hasField("message") and (type(focused.message) = "roArray" or type(focused.message) = "roSGNodeArray")
                dialogTitle = dialogTitle + " text=" + Chr(34) + focused.message.join(" | ").Left(400) + Chr(34)
            end if
        end if
        if focused.id <> "" then name = name + "#" + focused.id
        chain.push(name)
        node = focused
    end for
    ' how much the focused list holds (a feed that loaded has items)
    items = ""
    if node.hasField("content") and node.content <> invalid
        items = " items=" + node.content.getChildCount().toStr()
    end if
    home = m.top.findNode("HomeScreen")
    if home <> invalid
        rows = home.findNode("rowList")
        if rows <> invalid and rows.content <> invalid then items = items + " homeRows=" + rows.content.getChildCount().toStr()
    end if
    player = ""
    container = m.top.findNode("VideoContainer")
    if container <> invalid and container.getChildCount() > 0 then player = " player=open"
    first = chain.count() - 4
    if first < 0 then first = 0
    short = []
    for i = first to chain.count() - 1
        short.push(chain[i])
    end for
    state = "screen=" + screen + player + items + " focus=" + short.join(" > ") + dialogTitle
    if state <> m.lastState
        m.lastState = state
        print "BOOT CHECK STATE: " + state
    end if
end sub
]]></script>
    <children>
        <Group id="MainSceneContainer" />
    </children>
</component>
`;

function mainBrs(seconds) {
    return `sub Main(args as object)
    screen = CreateObject("roSGScreen")
    port = CreateObject("roMessagePort")
    screen.setMessagePort(port)
    scene = screen.CreateScene("BootCheckScene")
    screen.show()
    scene.launchArgs = args
    timer = CreateObject("roTimespan")
    while timer.TotalSeconds() < ${seconds}
        msg = wait(1000, port)
        if type(msg) = "roSGScreenEvent" and msg.isScreenClosed() then return
    end while
    print "BOOT CHECK PASSED"
end sub
`;
}

function manifest(libManifest) {
    const pick = (key) => (libManifest.match(new RegExp(`^${key}=.*$`, "m")) || [`${key}=0`])[0];
    return ["title=PlayletBootCheck", pick("major_version"), pick("minor_version"), pick("build_version"), "rsg_version=1.3", "ui_resolutions=hd", ""].join("\n");
}

// Namespace functions referenced without being called. Legitimate uses are callbacks and
// function tables; anything else is usually a local variable bsc rewrote.
function findShadowedVariables(files) {
    const defined = new Set();
    for (const text of Object.values(files)) {
        for (const m of text.matchAll(/^\s*(?:function|sub)\s+(\w+_\w+)\s*\(/gim)) {
            defined.add(m[1].toLowerCase());
        }
    }
    const allowed = [
        /FuncName\(\s*\w+\s*\)/i,
        /CreateCallback\(\s*\w+\s*\)/i,
        /RetryIf\(\s*\w+\s*\)/i,
        /^\s*"?\w+"?\s*:\s*_*\w+_\w+\s*,?\s*$/, // function table entry
        /^\s*[\w.]+\s*=\s*_*\w+_\w+\s*$/, // method wiring: instance.x = Ns_func
    ];
    const problems = [];
    for (const [name, text] of Object.entries(files)) {
        // parameters of the function being read: a parameter swapped for Ns_<same name> is always the bug, even
        // where the line looks like a function table entry ({ owner: Ns_Owner })
        let params = new Set();
        text.split("\n").forEach((line, i) => {
            const code = line.split("'")[0].replace(/"[^"]*"/g, '""');
            const header = code.match(/^\s*(?:function|sub)\s+\w+\s*\(([^)]*)\)/i);
            if (header) {
                params = new Set([...header[1].matchAll(/(\w+)\s+as\b|(\w+)\s*(?:=|,|$)/gi)].map((m) => (m[1] || m[2] || "").toLowerCase()).filter(Boolean));
                return;
            }
            const swapped = [...code.matchAll(/\b\w+?_(\w+)\b(?!\s*\()/g)].find((m) => defined.has(m[0].toLowerCase()) && params.has(m[1].toLowerCase()));
            if (swapped) {
                problems.push(`${name}:${i + 1}: ${line.trim()}`);
                return;
            }
            if (/^\s*(function|sub)\b/i.test(code) || allowed.some((re) => re.test(line))) return;
            for (const m of code.matchAll(/\b(\w+_\w+)\b(?!\s*\()/g)) {
                if (defined.has(m[1].toLowerCase())) {
                    problems.push(`${name}:${i + 1}: ${line.trim()}`);
                    break;
                }
            }
        });
    }
    return problems;
}

// Where brs-engine differs from a real Roku, the test copy is made to behave like the TV so the
// emulator doesn't report crashes TVs never have. Keep this list short and specific.
function emulatorShims(xml) {
    // an unset vector2d field reads as [] in the emulator and [0, 0] on a Roku
    return xml.replace(/<field\b(?=[^>]*\btype="vector2d")(?![^>]*\bvalue=)([^>]*?)(\s*\/?>)/g, '<field$1 value="[0,0]"$2');
}

async function buildChannel(libZipPath, seconds, fakeCrash, kidLock, guest) {
    const lib = await JSZip.loadAsync(fs.readFileSync(libZipPath));
    const out = new JSZip();
    const code = {};
    let libManifest = "";
    for (const entry of Object.values(lib.files)) {
        if (entry.dir) continue;
        if (entry.name === "manifest") {
            libManifest = await entry.async("string");
            continue;
        }
        if (/\.(brs|xml|json5?)$/i.test(entry.name)) {
            // the emulator has no component library volume: libpkg: is the package itself here
            let text = (await entry.async("string")).replace(/libpkg:\//g, "pkg:/");
            if (entry.name.endsWith(".xml")) text = emulatorShims(text);
            if (/\.(brs|xml)$/i.test(entry.name)) code[entry.name] = text;
            out.file(entry.name, text);
        } else {
            out.file(entry.name, await entry.async("uint8array"));
        }
    }
    out.file("manifest", manifest(libManifest));
    out.file("components/BootCheck/BootCheckScene.xml", TEST_SCENE.replace("__LAST_EXIT_INFO__", fakeCrash ? `m.top.lastExitInfo = ${FAKE_CRASH}` : "").replace("__KID_LOCK__", kidLockCode(kidLock)).replace("__GUEST_SETUP__", guest ? "GuestTestSetup()" : "").replace("__GUEST_TEST__", guest ? `m.guestStart = m.top.createChild("Timer") : m.guestStart.duration = 22 : m.guestStart.observeField("fire", "GuestTestStart") : m.guestStart.control = "start"` : "").replace("__KID_LOCK_TEST__", kidLock ? `m.kidStart = m.top.createChild("Timer") : m.kidStart.duration = 8 : m.kidStart.observeField("fire", "KidLockTestStart") : m.kidStart.control = "start"` : ""));
    out.file("source/BootCheckMain.brs", mainBrs(seconds));
    return { zip: await out.generateAsync({ type: "nodebuffer" }), code, libManifest };
}

const sleep = (ms) => new Promise((r) => setTimeout(r, ms));

// The emulator's own output, without the check's status lines (a dialog's text can quote an error).
const emulatorLines = (output) => output.split("\n").filter((l) => !/BOOT CHECK/.test(l));
const CRASH = /EXIT_BRIGHTSCRIPT_CRASH|runtime error|compile error/i;
const hasCrash = (output) => emulatorLines(output).some((l) => CRASH.test(l));

// The guided part of the walkthrough. It reads the state the test scene prints (open screen, focus,
// list size, player) and steers by it, so it reaches every nav bar screen even where the emulator
// moves focus a little differently from a TV. Per screen: go in, move down, open an item, back out.
// On Home it also opens a video and lets it play.
async function guidedWalk(io, navScreens) {
    const atNav = () => io.state().focus.includes("NavBar");
    const toNav = async () => {
        for (let i = 0; i < 6 && !atNav(); i++) await io.press(io.state().focus.includes("Dialog") ? "Back" : "Left", 900);
    };
    const visited = [];
    for (let target = 0; target < navScreens.length; target++) {
        await toNav();
        for (let i = 0; i < navScreens.length + 4 && io.state().screen !== navScreens[target]; i++) {
            if (io.state().focus.includes("Dialog")) {
                await io.press("Back", 1200); // a message popped up (e.g. "Updated to ..."): close it
                continue;
            }
            if (!atNav()) await toNav();
            const here = navScreens.indexOf(io.state().screen);
            await io.press(here !== -1 && here > target ? "Up" : "Down", 1500);
        }
        if (io.state().screen !== navScreens[target]) continue;
        visited.push(navScreens[target]);
        if (navScreens[target] === "HomeScreen") {
            await io.waitFor(() => true, 8000); // let the feed load
            await io.press("Right", 2000);
            await io.press("Select", 4000);
            if (!io.state().player) await io.press("Select", 4000);
            await io.waitFor((st) => st.player, 8000);
            io.note(io.state().player ? "a video opened in the player" : "no video player opened from Home");
            await io.press("Back", 2000);
            await io.press("Back", 2000);
            await toNav();
        }
        await io.press("Right", 1500);
        if (!atNav()) {
            await io.press("Down", 800);
            await io.press("Select", 3000);
            await io.press("Back", 1500);
        }
    }
    io.note(`guided part reached ${visited.length} of ${navScreens.length} screens`);
}

// Seeded so a failure can be replayed with the same --seed.
function randomWalk(count, seed) {
    let state = seed >>> 0 || 1;
    const next = () => ((state = (Math.imul(state, 1664525) + 1013904223) >>> 0) / 4294967296);
    const keys = ["Up", "Down", "Left", "Right", "Up", "Down", "Left", "Right", "Select", "Select", "Back", "Play", "Fwd", "Rev", "Info"];
    const steps = [];
    for (let i = 0; i < count; i++) {
        const key = keys[Math.floor(next() * keys.length)];
        steps.push([key, key === "Select" ? 1500 : 450]);
    }
    return steps;
}

function runEmulator(channelZip, seconds, walk) {
    const cli = require.resolve("brs-node/bin/brs.cli.js");
    const level = process.env.BOOT_CHECK_LOG_LEVEL || "warning"; // debug: the emulator's own trace too
    const flags = walk ? ["-e", "-d", "-g", level] : ["-d", "-g", level];
    return new Promise((resolve) => {
        const child = spawn(process.execPath, [cli, ...flags, channelZip], { stdio: ["ignore", "pipe", "pipe"] });
        let output = "";
        let finished = false;
        child.stdout.on("data", (d) => (output += d));
        child.stderr.on("data", (d) => (output += d));
        const kill = setTimeout(() => child.kill("SIGKILL"), (seconds + 90) * 1000);
        child.on("close", (code) => {
            finished = true;
            clearTimeout(kill);
            resolve({ code, output });
        });
        if (!walk) return;
        const crashed = () => finished || hasCrash(output);
        let n = 0;
        const io = {
            state() {
                const all = [...output.matchAll(/BOOT CHECK STATE: screen=(\S*)( player=open)?( items=(\d+))?( homeRows=\d+)? focus=(.*)/g)];
                const m = all[all.length - 1];
                return m ? { screen: m[1], player: !!m[2], items: m[4] ? parseInt(m[4], 10) : -1, focus: m[6] } : { screen: "", player: false, items: -1, focus: "" };
            },
            async press(key, wait = 700) {
                if (crashed()) throw new Error("stopped");
                n++;
                output += `BOOT CHECK KEY ${n}: ${key}\n`;
                try {
                    await fetch(`http://127.0.0.1:8060/keypress/${key}`, { method: "POST" });
                } catch (e) {
                    output += `BOOT CHECK: ECP keypress failed: ${e.message}\n`;
                }
                await sleep(wait);
            },
            async waitFor(pred, ms) {
                const until = Date.now() + ms;
                while (Date.now() < until && !crashed() && !pred(io.state())) await sleep(250);
            },
            note(text) {
                output += `BOOT CHECK NOTE: ${text}\n`;
            },
        };
        (async () => {
            const started = Date.now();
            while (!finished && !output.includes("BOOT CHECK: MainScene created") && Date.now() - started < 60000) await sleep(500);
            await sleep(walk.settleMs);
            try {
                await guidedWalk(io, walk.navScreens);
                for (const [key, wait] of walk.randomSteps) await io.press(key, wait);
            } catch (e) {
                if (e.message !== "stopped") io.note(`walkthrough error: ${e.message}`);
            }
            io.note(`walkthrough sent ${n} presses`);
            // done: give a late crash a few seconds to show, then stop instead of waiting out the clock
            await sleep(4000);
            if (!crashed()) {
                output += "BOOT CHECK PASSED\n";
                child.kill("SIGKILL");
            }
        })();
    });
}

async function main() {
    const args = parseArgs();
    if (!fs.existsSync(args.lib)) {
        console.error(`No ${args.lib}: run npm run build:lib:prod first`);
        process.exit(1);
    }
    const work = fs.mkdtempSync(path.join(os.tmpdir(), "playlet-boot-check-"));
    try {
        let walk = null;
        let seconds = args.seconds;
        if (args.walk) {
            const mainScene = await (await JSZip.loadAsync(fs.readFileSync(args.lib))).file("components/MainScene.xml").async("string");
            const navScreens = [...mainScene.matchAll(/<NavBarItemContent[^>]*?screen="(\w+)"/g)].map((m) => m[1]);
            const randomSteps = randomWalk(args.presses, args.seed);
            walk = { navScreens, randomSteps, settleMs: 15000 };
            // guided part: up to ~25 s a screen; then the random presses
            seconds = Math.max(args.seconds, 15 + navScreens.length * 25 + 30 + Math.ceil(randomSteps.reduce((t, [, w]) => t + w + 50, 0) / 1000));
        }
        const { zip, code, libManifest } = await buildChannel(args.lib, seconds, args.fakeCrash, args.kidLock, args.guest);
        const version = ["major_version", "minor_version", "build_version"].map((k) => parseInt((libManifest.match(new RegExp(`^${k}=(\\d+)`, "m")) || [0, 0])[1], 10)).join(".");
        console.log(`Boot check: playlet-lib ${version} from ${args.lib}`);

        const shadowed = args.emulatorOnly ? [] : findShadowedVariables(code);
        if (shadowed.length > 0) {
            console.error("FAILED: namespace functions used where a variable was probably meant (rename the variable):");
            shadowed.forEach((p) => console.error("  " + p));
            process.exitCode = 1;
            return;
        }
        if (!args.emulatorOnly) console.log("Compiled code: no variables swapped for namespace functions");

        const channelZip = path.join(work, "boot-check.zip");
        fs.writeFileSync(channelZip, zip);
        console.log(walk ? `Running in the emulator: every screen, then ${walk.randomSteps.length} random presses (seed ${args.seed}), up to ${seconds} s...` : `Running in the emulator for ${seconds} s...`);
        const { output } = await runEmulator(channelZip, seconds, walk);
        fs.writeFileSync(path.join(work, "emulator.log"), output);

        const crashed = hasCrash(output);
        const passed = output.includes("BOOT CHECK PASSED");
        if (crashed || !passed) {
            const lines = output.split("\n");
            const at = lines.findIndex((l) => !/BOOT CHECK/.test(l) && /runtime error|compile error|Backtrace|BrightScript Micro Debugger/i.test(l));
            const before = lines.slice(0, Math.max(0, at)).filter((l) => /BOOT CHECK (STATE|KEY)/.test(l)).slice(-8);
            console.error(crashed ? "FAILED: the app crashed:" : "FAILED: the app did not finish the run:");
            if (before.length > 0) console.error("Last steps before it:\n  " + before.join("\n  "));
            console.error(lines.slice(Math.max(0, at - 2), at + 40).join("\n") || output.slice(-4000));
            console.error(`Full emulator log: ${path.join(work, "emulator.log")}`);
            args.keep = true;
            process.exitCode = 1;
            return;
        }
        const errors = output.split("\n").filter((l) => /BRIGHTSCRIPT: ERROR/.test(l));
        if (errors.length > 0) {
            console.log(`Emulator warnings (not fatal):\n  ${errors.slice(0, 10).join("\n  ")}`);
        }
        if (args.guest) {
            const on = (output.match(/BOOT CHECK GUEST: on: (.*)/) || [0, ""])[1];
            const off = (output.match(/BOOT CHECK GUEST: off: (.*)/) || [0, ""])[1];
            console.log(`Guest mode: ${on || "(on not reached)"}; ${off || "(off not reached)"}`);
            const okOn = on.includes("before=Owner") && on.includes("during=Guests") && on.includes("guestMode=true") && on.includes('card="Leave guest mode"') && on.includes("saved=true");
            const home = (output.match(/BOOT CHECK GUEST: home: (.*)/) || [0, ""])[1];
            const homeAfter = (output.match(/BOOT CHECK GUEST: home after: (.*)/) || [0, ""])[1];
            console.log(`Guest Home rows: ${home || "(not reached)"}; after: ${homeAfter.slice(0, 80) || "(not reached)"}`);
            const okHome = home.startsWith("guest_") && home.includes("chips=false") && !homeAfter.startsWith("guest_") && homeAfter.includes("chips=true");
            if (!okHome) {
                console.error("FAILED: guest mode Home did not switch to the rows that need no account (and back)");
                console.error(`Full emulator log: ${path.join(work, "emulator.log")}`);
                args.keep = true;
                process.exitCode = 1;
                return;
            }
            const newGuest = (output.match(/BOOT CHECK GUEST: new guest: (.*)/) || [0, ""])[1];
            console.log(`New guest: ${newGuest || "(not reached)"}`);
            if (newGuest !== "bookmarks during=none guest=Guest group after=none watched=0 guestBookmarksSaved=false account=Guests") {
                console.error("FAILED: guests saw the owner's bookmarks, or New guest left the last guest's videos or bookmarks");
                console.error(`Full emulator log: ${path.join(work, "emulator.log")}`);
                args.keep = true;
                process.exitCode = 1;
                return;
            }
            const okOff = off.includes("after=Owner") && off.includes("bookmarks=Owner group") && off.includes("guestMode=false") && off.includes('card="Guest mode"') && off.includes("saved=false");
            if (!okOn || !okOff) {
                console.error(`FAILED: guest mode ${!okOn ? "did not set the owner's account aside" : "did not bring the owner's account back"}`);
                console.error(`Full emulator log: ${path.join(work, "emulator.log")}`);
                args.keep = true;
                process.exitCode = 1;
                return;
            }
        }
        if (args.kidLock) {
            const before = (output.match(/BOOT CHECK KIDLOCK: before the PIN: (.*)/) || [0, ""])[1];
            const after = (output.match(/BOOT CHECK KIDLOCK: after the PIN: (.*)/) || [0, ""])[1];
            const asked = before.includes("player=false") && before.includes('dialog="Kid lock"');
            const opened = after.includes("player=true");
            console.log(`Kid lock: before the PIN ${before || "(not reached)"}; after it ${after || "(not reached)"}`);
            if (!asked || !opened) {
                console.error(`FAILED: Kid lock ${!asked ? "did not stop the video and ask for the PIN" : "did not let the video open after the right PIN"}`);
                console.error(`Full emulator log: ${path.join(work, "emulator.log")}`);
                args.keep = true;
                process.exitCode = 1;
                return;
            }
        }
        if (walk) {
            const screens = new Set();
            for (const m of output.matchAll(/BOOT CHECK STATE: screen=(\S*)/g)) if (m[1]) screens.add(m[1]);
            const sent = (output.match(/walkthrough sent (\d+)/) || [0, "?"])[1];
            console.log(`Screens reached: ${[...screens].join(", ") || "none reported"}`);
            for (const m of output.matchAll(/BOOT CHECK NOTE: (.*)/g)) if (!m[1].startsWith("walkthrough sent")) console.log(`Note: ${m[1]}`);
            console.log(`PASSED: ${sent} presses without a crash`);
        } else {
            console.log(`PASSED: MainScene started and ran ${seconds} s without crashing`);
        }
    } finally {
        if (!args.keep) fs.rmSync(work, { recursive: true, force: true });
    }
}

main().catch((e) => {
    console.error(e);
    process.exit(1);
});
