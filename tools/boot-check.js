// Boots a built playlet-lib.zip in the brs-engine Roku emulator and fails if it crashes, so a broken
// build never reaches the TVs (a sideloaded app that crashes stops in the debugger, which looks like a
// frozen screen). Also checks the compiled code for local variables that bsc swapped for a namespace
// function of the same name, the bug behind the 4.24.29 freeze.
//
// Usage: node tools/boot-check.js [--lib dist/playlet-lib.zip] [--seconds 40] [--keep] [--emulator-only]
// npm run test:boot

const fs = require("fs");
const os = require("os");
const path = require("path");
const { spawn } = require("child_process");
const JSZip = require("jszip");

function parseArgs() {
    const args = { lib: "dist/playlet-lib.zip", seconds: 40, keep: false, emulatorOnly: false };
    const argv = process.argv.slice(2);
    for (let i = 0; i < argv.length; i++) {
        if (argv[i] === "--lib") args.lib = argv[++i];
        else if (argv[i] === "--seconds") args.seconds = parseInt(argv[++i], 10);
        else if (argv[i] === "--keep") args.keep = true;
        else if (argv[i] === "--emulator-only") args.emulatorOnly = true;
        else throw new Error(`Unknown argument ${argv[i]}`);
    }
    return args;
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
    m.top.findNode("MainSceneContainer").createChild("MainScene")
    m.top.libSceneCreated = true
    print "BOOT CHECK: MainScene created"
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
        text.split("\n").forEach((line, i) => {
            const code = line.split("'")[0].replace(/"[^"]*"/g, '""');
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

async function buildChannel(libZipPath, seconds) {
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
            const text = (await entry.async("string")).replace(/libpkg:\//g, "pkg:/");
            if (/\.(brs|xml)$/i.test(entry.name)) code[entry.name] = text;
            out.file(entry.name, text);
        } else {
            out.file(entry.name, await entry.async("uint8array"));
        }
    }
    out.file("manifest", manifest(libManifest));
    out.file("components/BootCheck/BootCheckScene.xml", TEST_SCENE);
    out.file("source/BootCheckMain.brs", mainBrs(seconds));
    return { zip: await out.generateAsync({ type: "nodebuffer" }), code, libManifest };
}

function runEmulator(channelZip, seconds) {
    const cli = require.resolve("brs-node/bin/brs.cli.js");
    return new Promise((resolve) => {
        const child = spawn(process.execPath, [cli, "-d", "-g", "warning", channelZip], { stdio: ["ignore", "pipe", "pipe"] });
        let output = "";
        child.stdout.on("data", (d) => (output += d));
        child.stderr.on("data", (d) => (output += d));
        const kill = setTimeout(() => child.kill("SIGKILL"), (seconds + 90) * 1000);
        child.on("close", (code) => {
            clearTimeout(kill);
            resolve({ code, output });
        });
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
        const { zip, code, libManifest } = await buildChannel(args.lib, args.seconds);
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
        console.log(`Running in the emulator for ${args.seconds} s...`);
        const { output } = await runEmulator(channelZip, args.seconds);
        fs.writeFileSync(path.join(work, "emulator.log"), output);

        const crashed = /EXIT_BRIGHTSCRIPT_CRASH|runtime error/i.test(output);
        const passed = output.includes("BOOT CHECK PASSED");
        if (crashed || !passed) {
            const lines = output.split("\n");
            const at = lines.findIndex((l) => /runtime error|Backtrace|BrightScript Micro Debugger/i.test(l));
            console.error(crashed ? "FAILED: the app crashed while starting:" : "FAILED: the app did not finish starting:");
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
        console.log(`PASSED: MainScene started and ran ${args.seconds} s without crashing`);
    } finally {
        if (!args.keep) fs.rmSync(work, { recursive: true, force: true });
    }
}

main().catch((e) => {
    console.error(e);
    process.exit(1);
});
