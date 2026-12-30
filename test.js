// Runs the bot in Cloudflare's own runtime (wrangler dev) against a stand-in for Discord: node test.js
import assert from "node:assert";
import { spawn } from "node:child_process";
import { once } from "node:events";
import { createServer } from "node:http";
import { WebSocketServer } from "ws";

const TOKEN = "made.up.token", ROLE = "222222222222222222", SERVER = "111111111111111111", PORT = 8800 + (process.pid % 500);
const wait = (ms) => new Promise((done) => setTimeout(done, ms));
const until = async (what, look, seconds = 20) => {
  for (let i = 0; i < seconds * 10; i++, await wait(100)) if (await look()) return console.log("ok  ", what);
  throw new Error("not seen: " + what);
};
const member = (id, more = {}) => ({ guild_id: SERVER, user: { id, username: "m" + id, ...more.user }, roles: [], joined_at: new Date().toISOString(), pending: false, ...more, ...(more.user && { user: { id, ...more.user } }) });

const given = [], sessions = [];
const roles = [{ id: SERVER, name: "@everyone" }, { id: "444444444444444444", name: "Member", managed: true }, { id: ROLE, name: "Member" }];
let members = [], refuse = 0, limited = 0, closeWith = 0, socket, resumes = 0;
const http = createServer((request, response) => {
  const say = (status, body, more) => { response.writeHead(status, { "content-type": "application/json", ...more }); response.end(body === undefined ? undefined : JSON.stringify(body)); };
  if (request.headers.authorization !== "Bot " + TOKEN) return say(401, { message: "401: Unauthorized" });
  const url = new URL(request.url, "http://x");
  if (url.pathname === "/gateway/bot") return say(200, { url: `ws://127.0.0.1:${PORT}`, session_start_limit: { remaining: 1000 } });
  if (url.pathname === `/guilds/${SERVER}/members`) return say(200, url.searchParams.get("after") === "0" ? members : []);
  const put = url.pathname.match(new RegExp(`^/guilds/${SERVER}/members/(\\d+)/roles/${ROLE}$`));
  if (put && request.method === "PUT") {
    if (refuse) return say(403, { code: 50013, message: "Missing Permissions" });
    if (limited-- > 0) return say(429, { retry_after: 0.3 }, { "retry-after": "1" });
    given.push(put[1]);
    return say(204);
  }
  say(404, {});
});
const send = (op, d, t, to = socket) => to.send(JSON.stringify({ op, d, t, s: op === 0 ? ++to.count : null }));
new WebSocketServer({ server: http }).on("connection", (it) => {
  socket = it; it.count = 0; it.beats = 0;
  send(10, { heartbeat_interval: 400 }, null, it);
  it.on("message", (data) => {
    const { op, d } = JSON.parse(data);
    if (op === 1) { it.beats++; if (!it.deaf) send(11, undefined, null, it); }
    if (op === 2) {
      if (closeWith) return it.close(closeWith);
      if (d.token !== TOKEN) return it.close(4004);
      assert.equal(d.intents, 3);
      sessions.push(it);
      send(0, { session_id: "s" + sessions.length, resume_gateway_url: `ws://127.0.0.1:${PORT}`, user: { id: "9", username: "Welcome" }, application: { id: "987654321987654321" } }, "READY", it);
      send(0, { id: SERVER, name: "Pocket VI", roles, members: [] }, "GUILD_CREATE", it);
    }
    if (op === 6) { resumes++; assert.equal(d.session_id, "s" + sessions.length); send(0, {}, "RESUMED", it); }
  });
});
http.listen(PORT, "127.0.0.1");
await once(http, "listening");

let worker, address, output = "";
async function start(token, role, keep) {
  const args = ["wrangler", "dev", "--ip", "127.0.0.1", "--port", String(PORT + 1), "--test-scheduled", "--persist-to", keep, "--show-interactive-dev-session=false",
    "--var", `DISCORD_TOKEN:${token}`, "--var", `ROLE:${role}`, "--var", `DISCORD_API:http://127.0.0.1:${PORT}`];
  worker = spawn("npx", args, { cwd: import.meta.dirname, detached: true, env: { ...process.env, WRANGLER_SEND_METRICS: "false", CI: "1" } });
  output = "";
  for (const stream of [worker.stdout, worker.stderr]) stream.on("data", (data) => (output += data));
  address = `http://127.0.0.1:${PORT + 1}`;
  for (let i = 0; i < 300; i++, await wait(100)) if (/Ready on/.test(output)) return;
  throw new Error("the worker does not start:\n" + output);
}
async function stop() {
  process.kill(-worker.pid, "SIGTERM");
  await once(worker, "exit");
}
const look = async () => (await fetch(address)).text();
const tick = () => fetch(address + "/__scheduled?cron=*+*+*+*+*");
const { mkdtempSync } = await import("node:fs");
const { tmpdir } = await import("node:os");
const keep = mkdtempSync(tmpdir() + "/role-bot-");

try {
  await start(TOKEN, "@member", keep);
  await tick();
  await until("the timer connects the bot", () => sessions.length === 1);
  await until("the page says so", async () => /البوت شغال/.test(await look()) && /Welcome يعطي الرول لكل شخص يدخل Pocket VI/.test(await look()));
  send(0, member("1001"), "GUILD_MEMBER_ADD");
  await until("a new member gets the role", () => given.includes("1001"));
  send(0, member("1002", { user: { bot: true } }), "GUILD_MEMBER_ADD");
  send(0, member("1003", { pending: true }), "GUILD_MEMBER_ADD");
  send(0, member("1004", { guild_id: "333333333333333333" }), "GUILD_MEMBER_ADD");
  limited = 2;
  send(0, member("1005"), "GUILD_MEMBER_ADD");
  await until("also when Discord asks to wait", () => given.includes("1005"));
  assert.deepEqual(given, ["1001", "1005"]);
  console.log("ok   not a bot, not someone who has yet to accept the rules, not in another server");
  send(0, member("1003"), "GUILD_MEMBER_UPDATE");
  await until("the role comes after the rules are accepted", () => given.includes("1003"));
  send(0, member("1001"), "GUILD_MEMBER_UPDATE");
  await wait(300);
  assert.equal(given.filter((id) => id === "1001").length, 1);
  console.log("ok   a member whose role was taken away does not get it again");
  await until("it answers the heartbeat", () => socket.beats >= 3);

  send(7, null);
  await until("told to reconnect, it takes up the same session", () => resumes === 1);
  socket.deaf = true;
  await until("a dead connection is replaced", () => resumes === 2);
  send(0, member("1006"), "GUILD_MEMBER_ADD");
  await until("and goes on giving", () => given.includes("1006"));

  refuse = 1;
  send(0, member("1007"), "GUILD_MEMBER_ADD");
  await until("the page says when the role is above the bot's", async () => /اسحب رول البوت فوقه/.test(await look()));
  refuse = 0;

  await stop();
  await wait(1100);
  members = [member("1001", { joined_at: "2020-01-01T00:00:00Z" }), member("1008"), member("1009", { joined_at: "2020-01-02T00:00:00Z", pending: true })];
  roles[2].name = "Friend";
  await start(TOKEN, "@member", keep);
  await tick();
  await until("who joined while it was away gets the role, also when the role has a new name", () => given.includes("1008"));
  assert.equal(given.filter((id) => id === "1001").length, 1);
  console.log("ok   and those who were there before do not");
  send(0, member("1009"), "GUILD_MEMBER_UPDATE");
  await until("nobody is forgotten who read the rules meanwhile", () => given.includes("1009"));
  await stop();

  await start("wrong", ROLE, keep);
  await until("the page says when the token is wrong", async () => /التوكن غلط/.test(await look()));
  await stop();
  closeWith = 4014;
  await start(TOKEN, ROLE, keep);
  await until("the page says which switch is off", async () => /Server Members Intent/.test(await look()));
  await stop();
  closeWith = 0;
  await start(TOKEN, "Boss", keep);
  await until("the page says when the role is not there, and has the link that invites the bot", async () => /ما لقى رول اسمه «boss»/.test(await look()) && /client_id=987654321987654321&#38;scope=bot&#38;permissions=268435456/.test(await look()));
  send(0, { guild_id: SERVER, role: { id: "555555555555555555", name: "Boss" } }, "GUILD_ROLE_CREATE");
  await until("and takes the role as soon as it is made", async () => /لكل شخص يدخل Pocket VI/.test(await look()));
  await stop();
  await start(TOKEN, ROLE, keep);
  await until("the role's number does as well as its name", async () => /لكل شخص يدخل Pocket VI/.test(await look()));
  await stop();
  await start("", "", keep);
  await until("the page says what to fill in", async () => /ناقص التوكن/.test(await look()));
  await stop();
  console.log("all checks pass");
  process.exit(0);
} catch (error) {
  console.log("FAIL", error.message, "\n" + output.slice(-1500));
  try { process.kill(-worker.pid, "SIGKILL"); } catch {}
  process.exit(1);
}
