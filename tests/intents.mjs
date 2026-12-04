// zcash.node.configure through intents_module: another app's backend asks
// (tests/fixtures/node_configure_requester, which `nix run .#ui-tests`
// installs beside this app), the person confirms the chooser, Basecamp raises
// this app, and ZebradBackend::deliver shows the network asked for and answers.
import { readdirSync, readFileSync } from "node:fs";
import { join, resolve } from "node:path";

const root = process.env.LOGOS_QT_MCP || new URL("../result-mcp", import.meta.url).pathname;
const { test, run } = await import(resolve(root, "test-framework/framework.mjs"));

const APP = "zebrad_ui";
const REQUESTER = "node_configure_requester";

function sessionLog() {
  const logs = join(process.env.BASECAMP_TEST_USER_DIR, "logs");
  const file = readdirSync(logs).filter((f) => /^basecamp_.*\.log$/.test(f)).sort().pop();
  if (!file) throw new Error(`no session log in ${logs}`);
  return readFileSync(join(logs, file), "utf8");
}

async function find(app, objectName) {
  return ((await app.findByProperty("objectName", objectName)).matches ?? [])[0] ?? null;
}

async function requireObject(app, objectName, timeout = 30000) {
  let match = null;
  await app.waitFor(async () => {
    match = await find(app, objectName);
    if (!match) throw new Error(`no ${objectName}`);
  }, { timeout, interval: 250, description: `${objectName} to exist` });
  return match;
}

async function evalOn(app, objectName, expression) {
  const match = await requireObject(app, objectName);
  const res = await app.inspector.send("evaluate", { objectId: match.id, expression });
  if (res.error) throw new Error(`evaluate("${expression}") on ${objectName}: ${res.error}`);
  return res.result;
}

async function click(app, objectName) {
  const target = await requireObject(app, objectName);
  await app.inspector.send("click", { objectId: target.id });
}

async function waitForValue(app, objectName, expression, expected, description, timeout = 15000) {
  let last;
  await app.waitFor(async () => {
    last = await evalOn(app, objectName, expression);
    if (last !== expected) throw new Error(`${expression}: ${last}`);
  }, { timeout, interval: 250, description });
}

// Basecamp's sidebar anchors live in its own engine, where `backend` is.
async function showApp(app, name) {
  await click(app, `sidebar.app.${name}`);
  await waitForValue(app, `sidebar.app.${REQUESTER}`, "backend.currentVisibleApp", name, `${name} in front`);
}

async function confirmChooser(app) {
  await app.waitFor(async () => {
    const dialog = await find(app, "intentChooserDialog");
    const open = dialog && (await app.inspector.send("evaluate", { objectId: dialog.id, expression: "visible" })).result;
    if (open !== true) throw new Error("no chooser");
  }, { timeout: 15000, interval: 250, description: "the chooser" });
  await click(app, "intentChooserConfirm");
}

const network = (app) => evalOn(app, "zebradRoot", "root.backend.network");

test("intents: the node is stopped and the requester's backend is up", async (app) => {
  await waitForValue(app, "zebradRoot", "root.ready && root.stopped", true,
    "zebrad_ui's backend to report a stopped node", 60000);
  if (await network(app) !== "testnet") throw new Error(`network: ${await network(app)}`);
  await showApp(app, REQUESTER);
  await waitForValue(app, "requester.status", "text", "Status: idle", "the requester's backend", 60000);
});

test("intents: a request for mainnet raises the app on mainnet, and answers ok", async (app) => {
  await click(app, "requester.askMainnet");
  await confirmChooser(app);
  await waitForValue(app, `sidebar.app.${REQUESTER}`, "backend.currentVisibleApp", APP, "zebrad_ui raised");
  await waitForValue(app, "zebradRoot", "root.backend.network", "mainnet", "the network asked for");
  await waitForValue(app, "requester.status", "text", "Status: #1 ok", "the requester's result");
  const dropped = sessionLog().split("\n").find((l) => l.includes(`dropped a response from ${APP}_backend`));
  if (dropped) throw new Error(dropped);
});

test("intents: a network the app doesn't know is a bad request, and changes nothing", async (app) => {
  await showApp(app, REQUESTER);
  await click(app, "requester.askUnknown");
  await confirmChooser(app);
  await waitForValue(app, "requester.status", "text", "Status: #2 error: bad_request", "the requester's result");
  if (await network(app) !== "mainnet") throw new Error(`network: ${await network(app)}`);
});

run();
