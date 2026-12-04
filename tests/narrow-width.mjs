// At a phone's width the page is one column that scrolls down, and nothing on
// it passes the view's right edge or the card it sits in: the header, the
// node's card and its buttons, the mainnet notice, the settings with both
// ports on, and the warning before a port opens, which is a sheet there. The
// network picker is a sheet in a phone-wide window. Widened again, the network
// is beside the title at the header's end, the buttons are in a row, the form's
// labels beside its fields and the warning a centred dialog. Every test file
// shares one window size, so this narrows the view itself. Run with
// `nix run .#ui-tests`.
import { resolve } from "node:path";

const root = process.env.LOGOS_QT_MCP || new URL("../result-mcp", import.meta.url).pathname;
const { test, run } = await import(resolve(root, "test-framework/framework.mjs"));

// What the app gets in a 390 px window beside Basecamp's sidebar.
const PHONE = 290;

// Evaluated in the context of the object, so the view's ids resolve.
async function evalOn(app, objectName, expression) {
  const match = ((await app.findByProperty("objectName", objectName)).matches ?? [])[0];
  if (!match) throw new Error(`no ${objectName}`);
  const res = await app.inspector.send("evaluate", { objectId: match.id, expression });
  if (res.error) throw new Error(`${expression}: ${res.error}`);
  return res.result;
}
const onRoot = (app, expression) => evalOn(app, "zebradRoot", expression);

async function waitUntil(app, expression, description, timeout = 10000) {
  await app.waitFor(async () => {
    if (await onRoot(app, expression) !== true) throw new Error(`not yet: ${expression}`);
  }, { timeout, interval: 250, description });
}

// The outermost visible items, from `start` down, whose right edge passes the
// view's or the bordered box they sit in (a card, a field, the dialog), and the
// texts that paint past their own box. A sideways scroller's content is its own,
// as is a field's text.
const pastTheEdge = (start, paint = true) => `(function () {
  var out = [];
  function name(it) {
    return (it.objectName ? it.objectName + " " : "") + String(it).replace(/\\(0x.*$/, "").replace(/_QMLTYPE_\\d+/, "");
  }
  function walk(it, limit, box) {
    if (!it || !it.visible || it.width <= 0) return;
    var right = it.mapToItem(null, 0, 0).x + it.width;
    if (right > limit + 1) {
      out.push(name(it) + " to " + Math.round(right) + " past " + box + " at " + Math.round(limit));
      return;
    }
    if (it.contentWidth !== undefined && it.flickableDirection !== undefined && it.contentWidth > it.width + 1)
      return;
    if (${paint} && it.elide !== undefined && it.cursorPosition === undefined && it.text !== "" && !it.clip
        && it.elide === Text.ElideNone && it.contentWidth > it.width + 1) {
      out.push(name(it) + " '" + String(it.text).slice(0, 40) + "' paints " + Math.round(it.contentWidth) + " in " + Math.round(it.width));
      return;
    }
    var bordered = it.border !== undefined && it.border.width > 0;
    for (var i = 0; i < it.children.length; i++)
      walk(it.children[i], bordered ? right : limit, bordered ? name(it) : box);
  }
  walk(${start}, root.mapToItem(null, 0, 0).x + root.width, "the view");
  return JSON.stringify(out);
})()`;

// Laid out again after a change, then nothing past the edge.
async function nothingPastTheEdge(app, what, start = "root", paint = true) {
  let past = [];
  await app.waitFor(async () => {
    past = JSON.parse(await onRoot(app, pastTheEdge(start, paint)));
    if (past.length) throw new Error(past.join(", "));
  }, { timeout: 5000, interval: 250, description: `${what} inside the view` });
}

let desktopWidth = 0;

test("narrow width: the view comes up with the node stopped and its settings read", async (app) => {
  await waitUntil(app, "root.ready && root.stopped && root.cfgRead", "the node's state and settings", 60000);
  if (await onRoot(app, "root.backend.network") !== "testnet") throw new Error("not on testnet");
  desktopWidth = await onRoot(app, "root.width");
  if (desktopWidth < 840) throw new Error(`the view is ${desktopWidth} wide; the desktop checks need 840`);
});

test("narrow width: at a phone's width the page fits, the network under the title", async (app) => {
  await onRoot(app, `root.width = ${PHONE}`);
  await nothingPastTheEdge(app, "the page");
  await waitUntil(app, "header.wrapped", "the network under the title", 5000);
  // The title keeps one line, its badge beside it.
  if (await evalOn(app, "titleText", "lineCount") !== 1) throw new Error("the title wraps at a phone's width");
});

test("narrow width: with both ports on, at a non-loopback address, the settings fit", async (app) => {
  await onRoot(app, 'root.lwdOn = true; lwdField.text = "0.0.0.0:9067"; root.rpcOn = true; rpcField.text = "192.168.1.20:18232"');
  await nothingPastTheEdge(app, "the settings with both ports on");
  await onRoot(app, "root.loadForm()");
  await waitUntil(app, "!root.lwdOn && !root.rpcOn", "the ports off again", 5000);
});

test("narrow width: on mainnet, its notice fits a phone", async (app) => {
  await onRoot(app, 'root.backend.selectNetwork("mainnet")');
  await waitUntil(app, 'root.backend.network === "mainnet" && root.cfgRead', "mainnet's settings");
  if (await evalOn(app, "mainnetNotice", "visible") !== true) throw new Error("no mainnet notice");
  await nothingPastTheEdge(app, "the page on mainnet");
  await onRoot(app, 'root.backend.selectNetwork("testnet")');
  await waitUntil(app, 'root.backend.network === "testnet" && root.cfgRead', "testnet again");
});

test("narrow width: the warning before a port opens is a sheet that fits", async (app) => {
  for (const kind of ["lightwalletd", "jsonRpc"]) {
    await onRoot(app, `root.confirmKind = "${kind}"; exposeDialog.open()`);
    await waitUntil(app, "exposeDialog.opened", `the ${kind} warning open`, 5000);
    if (await evalOn(app, "exposeDialog", "sheet") !== true) throw new Error(`the ${kind} warning is not a sheet`);
    // The title is the design system's, on one line: until the design system wraps
    // dialog titles it runs past a phone's edge, so only its box is checked.
    await nothingPastTheEdge(app, `the ${kind} warning`, "exposeDialog.background.parent", false);
    await nothingPastTheEdge(app, `the ${kind} warning's body`, "exposeDialog.contentItem");
    await nothingPastTheEdge(app, `the ${kind} warning's buttons`, "exposeDialog.footer");
    await onRoot(app, "exposeDialog.close()");
    await waitUntil(app, "!exposeDialog.visible", `the ${kind} warning closed`, 5000);
  }
});

// A combo box measures its window's overlay, so that is what is narrowed here.
// The overlay is a child of the window's content item.
const OVERLAY = `(function () {
  var kids = root.Window.window.contentItem.children;
  for (var i = 0; i < kids.length; i++)
    if (String(kids[i]).indexOf("QQuickOverlay") === 0) return kids[i];
  throw new Error("no overlay");
})()`;

test("narrow width: in a phone-wide window the network picker is a sheet", async (app) => {
  const full = await onRoot(app, `${OVERLAY}.width`);
  await onRoot(app, `${OVERLAY}.width = 360`);
  try {
    await evalOn(app, "networkCombo", "popup.open()");
    await app.waitFor(async () => {
      if (await evalOn(app, "networkCombo", "popup.opened && sheet") !== true) throw new Error("not a sheet");
    }, { timeout: 5000, interval: 100, description: "the picker as a sheet" });
  } finally {
    await evalOn(app, "networkCombo", "popup.close()");
    await onRoot(app, `${OVERLAY}.width = ${full}`);
  }
});

test("narrow width: widened again, the desktop layout is back", async (app) => {
  await onRoot(app, `root.width = ${desktopWidth}`);
  await nothingPastTheEdge(app, "the page");
  await waitUntil(app, "!header.wrapped && !nodeButtons.stacked && settingsForm.labelsBeside", "the desktop layout", 5000);
  // The network sits at the end of the header, not where the spare room puts it.
  const headerEnd = await onRoot(app, "header.mapToItem(null, header.width, 0).x");
  const networkEnd = await evalOn(app, "networkCombo", "mapToItem(null, width, 0).x");
  if (Math.abs(headerEnd - networkEnd) > 1)
    throw new Error(`the network ends at ${Math.round(networkEnd)}, the header at ${Math.round(headerEnd)}`);
  await onRoot(app, 'root.confirmKind = "lightwalletd"; exposeDialog.open()');
  await waitUntil(app, "exposeDialog.opened", "the warning open", 5000);
  if (await evalOn(app, "exposeDialog", "sheet") !== false) throw new Error("the warning is a sheet on a desktop");
  await onRoot(app, "exposeDialog.close()");
  await evalOn(app, "networkCombo", "popup.open()");
  await app.waitFor(async () => {
    if (await evalOn(app, "networkCombo", "popup.opened") !== true) throw new Error("not open");
  }, { timeout: 5000, interval: 100, description: "the picker open" });
  if (await evalOn(app, "networkCombo", "sheet") !== false) throw new Error("the picker is a sheet on a desktop");
  await evalOn(app, "networkCombo", "popup.close()");
});

test("narrow width: in a view wider than the stats grid's maximum, the stats start where the card's text does", async (app) => {
  await onRoot(app, "root.width = 1800");
  try {
    await app.waitFor(async () => {
      const text = await evalOn(app, "heightText", "mapToItem(null, 0, 0).x");
      const stats = await evalOn(app, "peersText", "parent.mapToItem(null, 0, 0).x");
      if (Math.abs(text - stats) > 1) throw new Error(`the stats start at ${Math.round(stats)}, the card's text at ${Math.round(text)}`);
    }, { timeout: 5000, interval: 250, description: "the stats at the card's start" });
  } finally {
    await onRoot(app, `root.width = ${desktopWidth}`);
  }
});

run();
