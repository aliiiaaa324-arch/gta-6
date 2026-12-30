// A Discord bot that gives every new member one role. It runs on Cloudflare's free plan: a Durable Object keeps the connection to Discord
// open, and a timer looks after it once a minute. Opening the worker's address shows how it is doing.
import { DurableObject } from "cloudflare:workers";

const GUILDS = 1 << 0, GUILD_MEMBERS = 1 << 1; // intents: the servers with their roles, and who joins
const DISPATCH = 0, HEARTBEAT = 1, IDENTIFY = 2, RESUME = 6, RECONNECT = 7, INVALID_SESSION = 9, HELLO = 10, HEARTBEAT_ACK = 11;
const WRONG = {
  4004: "التوكن غلط. سو واحد جديد من Developer Portal ثم Bot ثم Reset Token، وحطه في DISCORD_TOKEN.",
  4014: "شغل Server Members Intent من Developer Portal ثم Bot ثم Privileged Gateway Intents، واضغط Save.",
};
const MANAGE_ROLES = 1 << 28;
const wait = (ms) => new Promise((done) => setTimeout(done, ms));

export default {
  async scheduled(event, env) {
    await env.BOT.getByName("bot").look();
  },
  async fetch(request, env) {
    if (new URL(request.url).pathname !== "/") return new Response("", { status: 404 });
    return new Response(page(await env.BOT.getByName("bot").look()), { headers: { "content-type": "text/html; charset=utf-8" } });
  },
};

const escape = (s) => String(s).replace(/[&<>"]/g, (c) => `&#${c.charCodeAt(0)};`);
const page = ({ good, text, invite }) => `<!doctype html><html lang="ar" dir="rtl"><meta name="viewport" content="width=device-width"><title>Role bot</title>
<body style="font:19px/1.7 system-ui;max-width:34rem;margin:15vh auto;padding:0 1.2rem;background:#111;color:#eee">
<h1 style="color:${good ? "#3ddc84" : "#ffb627"}">${good ? "البوت شغال" : "لسا ما اشتغل"}</h1>${text.map((line) => `<p>${escape(line)}`).join("")}
${invite ? `<p><a style="color:#8ab4ff" href="${escape(invite)}">أضف البوت لسيرفرك</a>` : ""}`;

export class Bot extends DurableObject {
  constructor(state, env) {
    super(state, env);
    this.api = env.DISCORD_API || "https://discord.com/api/v10";
    this.role = String(env.ROLE || "").trim().replace(/^@/, "").toLowerCase(); // its name or its number
    this.token = String(env.DISCORD_TOKEN || "").trim().replace(/^Bot\s+/i, "");
    this.servers = new Map(); // those that have the role: id -> { name, role }
    this.problem = this.name = "";
    this.names = new Map();
    this.given = 0;
    this.notBefore = 0; // no new connection earlier than this
    this.failures = 0;
  }

  /** Connects when there is no connection, and tells how the bot is doing. */
  async look() {
    if (!this.token || !this.role) {
      return { good: false, text: ["ناقص التوكن أو اسم الرول. من Settings ثم Variables and Secrets حط DISCORD_TOKEN وROLE."] };
    }
    if (!this.socket && Date.now() >= this.notBefore) await this.connect();
    for (let i = 0; i < 25 && this.socket && !this.ready; i++) await wait(200);
    const servers = [...this.servers.values()].map((server) => server.name);
    if (this.ready && !servers.length) return { good: false, text: [`${this.name} متصل، بس ما لقى رول اسمه «${this.role}» في أي سيرفر هو فيه.`], invite: this.invite };
    if (this.problem || !this.ready) return { good: false, text: [this.problem || "يتصل بديسكورد. افتح الصفحة مرة ثانية بعد دقيقة."] };
    return { good: true, text: [`${this.name} يعطي الرول لكل شخص يدخل ${servers.join("، ")}.`, `اللي أخذوه من آخر تشغيل: ${this.given}`] };
  }

  async connect() {
    this.notBefore = Date.now() + Math.min(15 * 60, 5 * 2 ** this.failures) * 1000; // Discord allows 1,000 new sessions a day
    this.failures++;
    try {
      let address = this.session?.address;
      if (!address) {
        const answer = await this.discord("GET", "/gateway/bot");
        if (answer.status === 401) return void (this.problem = WRONG[4004]);
        address = answer.ok ? (await answer.json()).url : "wss://gateway.discord.gg";
      }
      const answer = await fetch(address.replace(/^ws/, "http").replace(/\/?$/, "/?v=10&encoding=json"), { headers: { Upgrade: "websocket" } });
      if (!answer.webSocket) throw new Error(`status ${answer.status}`);
      const socket = (this.socket = answer.webSocket);
      this.ready = false;
      socket.addEventListener("message", (event) => socket === this.socket && this.hear(socket, JSON.parse(event.data)));
      socket.addEventListener("close", (event) => this.closed(socket, event.code));
      socket.addEventListener("error", () => this.closed(socket, 0));
      socket.accept();
    } catch (error) {
      this.session = null;
      this.problem = `ما قدر يتصل بديسكورد (${error.message}). يعيد المحاولة بروحه.`;
    }
  }

  closed(socket, code) {
    if (socket !== this.socket) return;
    clearInterval(this.beat);
    this.socket = null;
    this.ready = false;
    if (WRONG[code]) {
      this.problem = WRONG[code];
      this.notBefore = Date.now() + 5 * 60 * 1000;
    }
    if (code >= 4000 && code !== 4000) this.session = null;
    if (!WRONG[code]) this.ctx.waitUntil(wait(Math.max(0, this.notBefore - Date.now())).then(() => this.socket || this.connect()));
  }

  hangUp(socket, code) {
    this.closed(socket, 0);
    try { socket.close(code); } catch {}
  }

  hear(socket, { op, t, s, d }) {
    if (s) this.last = s;
    if (op === HELLO) {
      let answered = true;
      const beat = () => {
        if (!answered) return this.hangUp(socket, 4000); // dead: a new connection takes up where this one was
        answered = false;
        socket.send(JSON.stringify({ op: HEARTBEAT, d: this.last ?? null }));
      };
      this.heard = () => (answered = true);
      clearInterval(this.beat);
      this.beat = setInterval(beat, d.heartbeat_interval);
      socket.send(JSON.stringify(this.session
        ? { op: RESUME, d: { token: this.token, session_id: this.session.id, seq: this.last ?? null } }
        : { op: IDENTIFY, d: { token: this.token, intents: GUILDS | GUILD_MEMBERS, properties: { os: "linux", browser: "role-bot", device: "role-bot" } } }));
    } else if (op === HEARTBEAT) {
      socket.send(JSON.stringify({ op: HEARTBEAT, d: this.last ?? null }));
    } else if (op === HEARTBEAT_ACK) {
      this.heard?.();
    } else if (op === RECONNECT) {
      this.hangUp(socket, 4000);
    } else if (op === INVALID_SESSION) {
      if (!d) this.session = null;
      this.hangUp(socket, 4000);
    } else if (op === DISPATCH) {
      this.ctx.waitUntil(this.happened(t, d));
    }
  }

  async happened(what, d) {
    if (what === "READY") {
      this.session = { id: d.session_id, address: d.resume_gateway_url };
      this.name = d.user.username;
      this.invite = `https://discord.com/oauth2/authorize?client_id=${d.application.id}&scope=bot&permissions=${MANAGE_ROLES}`;
      this.servers.clear();
    }
    if (what === "READY" || what === "RESUMED") {
      this.ready = true;
      this.failures = this.notBefore = 0;
      this.problem = "";
    } else if (what === "GUILD_CREATE") {
      if (d.unavailable) return;
      this.names.set(d.id, d.name);
      const kept = await this.ctx.storage.get(`role ${d.id}`); // so that a new name for the role changes nothing
      const role = d.roles.find((r) => this.meant(r)) ?? d.roles.find((r) => r.id === kept?.id && this.role === kept.asked);
      if (role) await this.serve(d.id, role);
    } else if (what === "GUILD_ROLE_CREATE" || what === "GUILD_ROLE_UPDATE") {
      if (!this.servers.has(d.guild_id) && this.meant(d.role)) await this.serve(d.guild_id, d.role);
    } else if (what === "GUILD_ROLE_DELETE") {
      if (this.servers.get(d.guild_id)?.role === d.role_id) this.servers.delete(d.guild_id);
    } else if (what === "GUILD_DELETE") {
      this.servers.delete(d.id);
    } else if (what === "GUILD_MEMBER_ADD" || (what === "GUILD_MEMBER_UPDATE" && this.reading?.has(d.user.id))) {
      await this.welcome(d.guild_id, d);
    }
  }

  /** Is this the role to give? Discord hands out the managed ones (a bot's own, the boosters') itself. */
  meant(role) {
    return !role.managed && (role.id === this.role || role.name.trim().toLowerCase() === this.role);
  }

  async serve(server, role) {
    this.servers.set(server, { name: this.names.get(server) ?? "السيرفر", role: role.id });
    await this.ctx.storage.put(`role ${server}`, { id: role.id, asked: this.role });
    await this.missed(server);
  }

  /** Someone who still has to accept the server's rules gets the role after that, or they could skip them. */
  async welcome(server, member) {
    const role = this.servers.get(server)?.role;
    if (!role || member.user.bot || member.roles.includes(role)) return;
    this.reading ??= new Set();
    if (member.pending) return void this.reading.add(member.user.id);
    this.reading.delete(member.user.id);
    const answer = await this.discord("PUT", `/guilds/${server}/members/${member.user.id}/roles/${role}`);
    if (answer.ok) {
      this.given++;
      this.problem = "";
      const latest = await this.ctx.storage.get(`joined ${server}`);
      if (!(Date.parse(latest) > Date.parse(member.joined_at))) await this.ctx.storage.put(`joined ${server}`, member.joined_at);
    } else if (answer.status === 403) {
      this.problem = "البوت ما يقدر يعطي الرول. من Server Settings ثم Roles اسحب رول البوت فوقه، وتأكد إن عنده Manage Roles.";
    } else if (answer.status !== 404) {
      this.problem = `ديسكورد رفض إعطاء الرول (${answer.status}).`;
    }
  }

  /** Those who joined while the bot was away, and those who still read the rules. */
  async missed(server) {
    const since = await this.ctx.storage.get(`joined ${server}`);
    if (!since) return void (await this.ctx.storage.put(`joined ${server}`, new Date().toISOString()));
    for (let after = "0", members; after; after = members.length === 1000 ? members.at(-1).user.id : "") {
      const answer = await this.discord("GET", `/guilds/${server}/members?limit=1000&after=${after}`);
      if (!answer.ok) return;
      members = await answer.json();
      for (const member of members) if (member.pending || Date.parse(member.joined_at) > Date.parse(since)) await this.welcome(server, member);
    }
  }

  async discord(method, path) {
    for (let i = 0; ; i++) {
      const answer = await fetch(this.api + path, {
        method, headers: { authorization: `Bot ${this.token}`, "user-agent": "DiscordBot (role-bot, 1)", "x-audit-log-reason": "New member" },
      });
      if (answer.status === 429 && i < 5) await wait(Math.min(60, Number(answer.headers.get("retry-after")) || 1) * 1000);
      else if (answer.status >= 500 && i < 3) await wait(1000 * 2 ** i);
      else return answer;
    }
  }
}
