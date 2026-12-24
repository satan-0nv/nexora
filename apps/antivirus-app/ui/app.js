"use strict";
// The page of NEXORA Antivirus. File names are chosen by others, viruses included:
// they are always put in the page as text, never as HTML.
const { invoke } = window.__TAURI__.core;
const { listen } = window.__TAURI__.event;
const $ = id => document.getElementById(id);

const state = { antivirus: {}, shield: { on: "0" }, findings: [], scanning: false, busy: false };

// --- Small tools ---------------------------------------------------------------

function make(tag, text, name) {
  const item = document.createElement(tag);
  if (text !== undefined) item.textContent = text;
  if (name) item.className = name;
  return item;
}
function action(text, run, name) {
  const button = make("button", text, name);
  button.addEventListener("click", run);
  return button;
}
// A name in an old encoding is not valid UTF-8, and must still be readable.
function path(uri) {
  const text = uri.replace(/^file:\/\//, "");
  try { return decodeURIComponent(text); } catch { return text.replace(/%([0-9A-F]{2})/gi, (all, hex) => { const code = parseInt(hex, 16); return code < 128 ? String.fromCharCode(code) : "\uFFFD"; }); }
}
const base = uri => path(uri).split("/").pop() || path(uri);
const plural = (n, one, many) => `${n.toLocaleString("fr")} ${n > 1 ? many : one}`;
const lines = text => text.split("\n").filter(Boolean).map(line => line.split("\t"));
const values = text => Object.fromEntries(text.split("\n").filter(line => line.includes("=")).map(line => [line.slice(0, line.indexOf("=")), line.slice(line.indexOf("=") + 1)]));
function when(seconds) {
  const date = new Date(seconds * 1000), days = Math.round((new Date().setHours(0, 0, 0, 0) - new Date(date).setHours(0, 0, 0, 0)) / 86400000);
  const hour = date.toLocaleTimeString("fr", { hour: "2-digit", minute: "2-digit" });
  return days === 0 ? `Aujourd'hui, ${hour}` : days === 1 ? `Hier, ${hour}` : `${date.toLocaleDateString("fr", { day: "numeric", month: "long" })}, ${hour}`;
}
function say(text) {
  $("message").hidden = !text;
  $("message").firstElementChild.textContent = text;
}
function ask(title, text, yes) {
  const dialog = $("question");
  dialog.querySelector("h2").textContent = title;
  dialog.querySelector("p").textContent = text;
  dialog.querySelector(".main").textContent = yes;
  dialog.returnValue = "no";
  dialog.showModal();
  return new Promise(done => dialog.addEventListener("close", () => done(dialog.returnValue === "yes"), { once: true }));
}

// Asks for one thing, says what went wrong, and shows the new state.
async function order(name, list = [], good = "") {
  let answer;
  try { answer = await invoke("order", { name, values: list }); } catch (error) { answer = { code: 1, out: "", err: String(error) }; }
  if (answer.code === 126 || answer.code === 127) say("Rien n'a été changé : l'identification n'a pas été faite.");
  else if (answer.code !== 0) say(answer.err.trim().split("\n").pop() || "L'action a échoué.");
  else say(good);
  await refresh();
  return answer.code === 0;
}
async function read(name) {
  try {
    const answer = await invoke("order", { name, values: [] });
    return answer.code === 0 ? answer.out : null;
  } catch { return null; }
}

// --- What is shown -------------------------------------------------------------

function show_home() {
  const { antivirus: av, shield } = state;
  const paused = state.findings.filter(item => item.state === "paused").length;
  const ready = av.program === "1" && av.signatures === "1", days = Number(av.days || 0), fresh = ready && days <= 7;
  const downloads = av.guard === "1" && ready, on = shield.on === "1";

  $("ring-downloads").classList.toggle("on", downloads);
  $("ring-signatures").classList.toggle("on", fresh);
  $("ring-shield").classList.toggle("on", on);
  $("ring-shield").classList.toggle("danger", paused > 0);

  const missing = [downloads, fresh, on].filter(item => !item).length;
  $("headline").textContent = paused ? (paused > 1 ? `${paused} programmes attendent ta décision` : "Un programme attend ta décision")
    : missing === 0 ? "Tout est allumé" : missing === 3 ? "Ce PC n'est pas surveillé" : missing === 1 ? "Il reste une protection à allumer" : "Il reste deux protections à allumer";
  $("subline").textContent = paused ? "Il est en pause et ne peut plus rien changer." : missing === 0 ? "Un virus très récent peut encore passer : n'ouvre que ce que tu connais."
    : "Il y a trois protections, contre trois sortes d'attaques. Rien n'est jamais supprimé sans ton accord.";
  $("paused-card").hidden = !paused;
  $("paused-card").firstElementChild.textContent = paused ? state.findings.find(item => item.state === "paused").text : "";

  const folder = av.folder ? base(av.folder) : "Téléchargements";
  $("downloads-text").textContent = ready ? `Chaque nouveau fichier de « ${folder} » est lu. Il faut 1,3 Go de mémoire libre pendant quelques secondes.` : "Il faut d'abord installer les virus connus, juste en dessous.";
  $("downloads-switch").checked = av.guard === "1";
  $("downloads-switch").disabled = !ready;

  const text = $("signatures-text"), button = $("signatures-button");
  text.classList.toggle("warn", ready && !fresh);
  text.textContent = !ready ? "Avec ClamAV, un antivirus libre. Environ 400 Mo à télécharger." : !fresh ? `Les signatures ont ${days} jours : les nouveaux virus passent.`
    : av.daily === "1" ? "Signatures à jour, téléchargées chaque jour." : "Signatures à jour. Elles ne se mettront plus à jour toutes seules.";
  button.hidden = fresh;
  button.textContent = ready ? "Mettre à jour" : "Installer";
  $("daily").hidden = !ready;
  $("daily-switch").checked = av.daily === "1";

  $("shield-text").textContent = on ? "Surveillé depuis le noyau. Un programme qui attaque est mis en pause." : "Arrête un rançongiciel ou un vol de mots de passe, même inconnu.";
  $("shield-switch").checked = on;
  for (const id of ["downloads-switch", "daily-switch", "shield-switch", "signatures-button"]) if (state.busy) $(id).disabled = true; else if (id !== "downloads-switch") $(id).disabled = false;

  $("paused-badge").hidden = !paused;
  $("paused-badge").textContent = paused;
}

const states = { stopped: "Arrêté", allowed: "Autorisé", over: "Terminé", seen: "Signalé" };
function show_findings() {
  const on = state.shield.on === "1", list = $("findings");
  $("shield-intro").textContent = !on ? "La surveillance est éteinte. Allume-la dans Protection." : Number(state.shield.lost) > 0
    ? `Allumé. ${plural(Number(state.shield.lost), "événement est arrivé", "événements sont arrivés")} trop vite et n'${Number(state.shield.lost) > 1 ? "ont" : "a"} pas été vu.` : "Le noyau dit ce que font les programmes. Quand l'un d'eux attaque, il est mis en pause et tu décides.";
  const order_of = item => item.state === "paused" ? 0 : 1;
  list.replaceChildren(...[...state.findings].sort((a, b) => order_of(a) - order_of(b)).map(item => {
    const box = make("div", undefined, item.state === "paused" ? "item paused" : "item"), about = make("div");
    about.append(make("h2", item.title), make("p", item.text), make("p", path(item.program), "path"));
    box.append(about);
    if (item.state !== "paused") { box.append(make("time", `${states[item.state] || ""}, ${when(item.when).toLowerCase()}`)); return box; }
    const actions = make("div", undefined, "actions");
    actions.append(
      action("Arrêter le programme", () => order("stop", [item.id], "Programme arrêté. Ses fichiers sont toujours là : analyse-les avant de les ouvrir."), "main"),
      action("Je le connais, le laisser repartir", async () => {
        if (await ask(`Laisser repartir « ${base(item.program)} » ?`, "Il pourra refaire la même chose, maintenant et plus tard. Fais-le seulement si c'est toi qui l'as lancé pour ça.", "Le laisser repartir"))
          order("allow", [item.id], "Le programme repart.");
      }));
    box.append(actions);
    return box;
  }));
  if (!state.findings.length) list.append(make("p", on ? "Rien à signaler." : "", "empty"));
}

function show_kept(rows) {
  $("kept-badge").hidden = !rows.length;
  $("kept-badge").textContent = rows.length;
  $("kept-list").replaceChildren(...rows.map(([id, uri, name, time]) => {
    const box = make("div", undefined, "item"), about = make("div"), actions = make("div", undefined, "actions");
    about.append(make("h2", base(uri)), make("p", `${name}. ${when(Number(time))}.`), make("p", path(uri), "path"));
    actions.append(
      action("Remettre", async () => { if (await ask(`Remettre « ${base(uri)} » ?`, "Il pourra de nouveau être ouvert, et l'antivirus ne le signalera plus.", "Remettre à sa place")) order("restore", [id], "Fichier remis à sa place."); }),
      action("Supprimer", async () => { if (await ask(`Supprimer « ${base(uri)} » ?`, "Il ne pourra plus être récupéré.", "Supprimer")) order("erase", [id], "Fichier supprimé."); }));
    box.append(about, actions);
    return box;
  }));
  if (!rows.length) $("kept-list").append(make("p", "La quarantaine est vide.", "empty"));
}

const kinds = { quick: "Analyse rapide", full: "Analyse complète", download: "Téléchargement", chosen: "Fichiers choisis" };
function show_history(rows) {
  $("history-list").replaceChildren(...rows.map(([time, kind, files, found]) => {
    const box = make("div", undefined, "item"), about = make("div");
    about.append(make("h2", kinds[kind] || kind), make("p", `${plural(Number(files), "fichier lu", "fichiers lus")}, ${Number(found) ? plural(Number(found), "suspect", "suspects") : "aucun virus connu"}`));
    box.append(about, make("time", when(Number(time))));
    return box;
  }));
  if (!rows.length) $("history-list").append(make("p", "Aucune analyse pour l'instant.", "empty"));
}

async function refresh_shield() {
  const shield = await read("shield");
  state.shield = shield === null ? { on: "0" } : values(shield);
  const list = state.shield.on === "1" ? await read("findings") : "";
  state.findings = lines(list || "").filter(item => item.length === 7).map(([id, time, now, kind, program, title, text]) => ({ id, when: Number(time), state: now, kind, program, title, text }));
  show_findings();
  show_home();
}
async function refresh() {
  const [antivirus, kept, history] = await Promise.all([read("status"), read("quarantine"), read("history")]);
  state.antivirus = values(antivirus || "");
  show_kept(lines(kept || ""));
  show_history(lines(history || ""));
  await refresh_shield();
}

// --- Scan ----------------------------------------------------------------------

let results = null;
function show_results(code) {
  const { found, strange, files, skipped } = results, box = $("scan-results");
  const failed = code !== 0 && code !== 6;
  $("scan-title").textContent = results.stopped ? "Analyse arrêtée" : code === 7 ? "Pas assez de mémoire libre" : code === 3 ? "Les virus connus manquent" : failed ? "L'analyse n'a pas pu se faire"
    : found.length ? plural(found.length, "fichier suspect", "fichiers suspects") : "Aucun virus connu trouvé";
  $("scan-text").textContent = results.stopped ? "Le reste des fichiers n'a pas été lu." : code === 7 ? "Il faut 1,3 Go. Ferme quelques programmes, puis recommence." : code === 3 ? "Installe-les dans Protection." : failed ? "Le résultat n'est pas fiable. Recommence."
    : found.length ? "N'ouvre pas ces fichiers. Un antivirus peut aussi se tromper." : `${plural(files, "fichier lu", "fichiers lus")}${skipped ? `, ${plural(skipped, "illisible", "illisibles")}` : ""}. Un virus récent ou caché peut échapper à l'analyse.`;
  box.replaceChildren();
  if (found.length) {
    const top = make("div", undefined, "group");
    top.append(make("h2", "Trouvé"));
    if (found.length > 1) top.append(action("Tout mettre en quarantaine", async () => { for (const item of [...found]) await keep(item, code); }));
    box.append(top);
    for (const item of found) {
      const row = make("div", undefined, "item"), about = make("div"), actions = make("div", undefined, "actions");
      about.append(make("h2", base(item.uri)), make("p", item.name), make("p", path(item.uri), "path"));
      actions.append(action("Mettre en quarantaine", () => keep(item, code), "main"), action("Ignorer", async () => {
        if (await ask(`Ne plus signaler « ${base(item.uri)} » ?`, "Fais-le seulement si tu sais d'où vient ce fichier. Il restera à sa place.", "Ne plus signaler") && await order("ignore", [item.uri], "Ce fichier ne sera plus signalé.")) drop(item, code);
      }));
      row.append(about, actions);
      box.append(row);
    }
  }
  if (strange.length) {
    const top = make("div", undefined, "group");
    top.append(make("h2", "Lancé tout seul, à vérifier"));
    box.append(top, ...strange.map(item => { const row = make("div", undefined, "item"), about = make("div"); about.append(make("h2", base(item.uri)), make("p", item.name), make("p", path(item.uri), "path")); row.append(about); return row; }));
  }
}
function drop(item, code) {
  results.found = results.found.filter(other => other !== item);
  results.files = results.files || 0;
  show_results(code);
  if (!results.found.length) { $("scan-title").textContent = "Plus aucun fichier suspect"; $("scan-text").textContent = "Les fichiers mis de côté sont dans Quarantaine."; }
}
async function keep(item, code) { if (await order("keep", [item.uri, item.name], `« ${base(item.uri)} » est en quarantaine.`)) drop(item, code); }

listen("scan", ({ payload }) => {
  const [what, a, b] = payload.split("\t");
  if (!results) return;
  if (what === "progress") {
    const done = Number(a), total = Number(b);
    if (done) { $("scan-progress").max = total; $("scan-progress").value = done; } else $("scan-progress").removeAttribute("value");
    $("scan-count").textContent = done ? `${done.toLocaleString("fr")} sur ${plural(total, "fichier", "fichiers")}` : "Chargement des signatures…";
  } else if (what === "found") results.found.push({ uri: a, name: b });
  else if (what === "strange") results.strange.push({ uri: a, name: b });
  else if (what === "end") { results.files = Number(a); results.skipped = Number(b); }
});

async function scan(kind, files = []) {
  if (state.scanning) return;
  if (kind === "folder" || (kind === "files" && !files.length)) {
    files = await invoke("choose", { folder: kind === "folder" });
    if (!files.length) return;
    kind = "files";
  }
  state.scanning = true;
  results = { found: [], strange: [], files: 0, skipped: 0, stopped: false };
  go("scan");
  $("scan-title").textContent = "Analyse en cours";
  $("scan-text").textContent = kind === "full" ? "Tous les fichiers que tu peux lire. Cela peut durer plus d'une heure." : "Tu peux continuer à utiliser le PC.";
  $("scan-count").textContent = "Recherche des fichiers…";
  $("scan-progress").removeAttribute("value");
  $("scan-results").replaceChildren();
  $("scan-choices").hidden = true;
  $("scan-running").hidden = false;
  let code = 1;
  try { code = await invoke("scan", { kind, files }); } catch (error) { say(String(error)); }
  state.scanning = false;
  $("scan-running").hidden = true;
  $("scan-choices").hidden = false;
  show_results(code);
  refresh();
}

// --- Buttons -------------------------------------------------------------------

function go(page) {
  for (const section of document.querySelectorAll("main > section")) section.hidden = section.id !== page;
  for (const button of document.querySelectorAll("nav button")) if (button.dataset.page === page) button.setAttribute("aria-current", "page"); else button.removeAttribute("aria-current");
  document.querySelector("main").scrollTop = 0;
}
for (const button of document.querySelectorAll("nav button")) button.addEventListener("click", () => { say(""); go(button.dataset.page); });
for (const button of document.querySelectorAll("[data-scan]")) button.addEventListener("click", () => scan(button.dataset.scan));
$("scan-stop").addEventListener("click", () => { results.stopped = true; invoke("cancel"); });
$("paused-card").addEventListener("click", () => go("shield"));
$("message").lastElementChild.addEventListener("click", () => say(""));

async function slow(name, good) {
  state.busy = true;
  show_home();
  say(name === "install" || name === "update" ? "Téléchargement en cours. Cela peut prendre quelques minutes." : "");
  try { return await order(name, [], good); } finally { state.busy = false; show_home(); }
}
$("downloads-switch").addEventListener("change", event => order(event.target.checked ? "guard-on" : "guard-off"));
$("daily-switch").addEventListener("change", event => slow(event.target.checked ? "daily-on" : "daily-off"));
$("shield-switch").addEventListener("change", event => slow(event.target.checked ? "shield-on" : "shield-off"));
$("signatures-button").addEventListener("click", async () => {
  if (state.antivirus.program !== "1" && !await ask("Installer l'antivirus ?", "NEXORA installe ClamAV et télécharge ses signatures, environ 400 Mo. Elles seront mises à jour chaque jour.", "Installer")) return;
  slow(state.antivirus.program === "1" ? "update" : "install", "Les virus connus sont à jour.");
});

// Opened again from a notification or the file manager.
listen("given", async ({ payload }) => {
  if (payload.length) return scan("files", payload);
  await refresh();
  if (state.findings.some(item => item.state === "paused")) go("shield");
});

// Something may be stopped while the window is open, or decided elsewhere.
setInterval(() => { if (!document.hidden && !state.busy) refresh_shield(); }, 4000);
document.addEventListener("visibilitychange", () => { if (!document.hidden && !state.busy) refresh(); });

(async () => {
  await refresh();
  const files = await invoke("given");
  if (files.length) scan("files", files);
  else if (state.findings.some(item => item.state === "paused")) go("shield");
})();
