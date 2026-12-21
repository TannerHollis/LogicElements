// Menu, theme, copy buttons, the marker in "On this page", and the search. Without it, the site still reads.
(() => {
  const all = (query, root = document) => [...root.querySelectorAll(query)];
  const one = (query) => document.querySelector(query);

  // Theme: follows the system until the reader picks one
  const root = document.documentElement, theme = one(".theme"), dark = matchMedia("(prefers-color-scheme: dark)");
  const isDark = () => (root.dataset.theme ? root.dataset.theme === "dark" : dark.matches);
  const nameTheme = () => { theme.textContent = isDark() ? "Light" : "Dark"; theme.setAttribute("aria-label", `Use the ${isDark() ? "light" : "dark"} theme`); };
  theme.onclick = () => {
    root.dataset.theme = isDark() ? "light" : "dark";
    try { localStorage.setItem("theme", root.dataset.theme); } catch { /* the choice lasts for this page */ }
    nameTheme();
  };
  dark.addEventListener("change", nameTheme);
  nameTheme();

  // Menu on small screens
  const menu = one("#menu"), openMenu = one(".open-menu");
  const showMenu = (on) => { menu.classList.toggle("open", on); openMenu.setAttribute("aria-expanded", on); openMenu.textContent = on ? "Close" : "Menu"; };
  openMenu.onclick = () => showMenu(!menu.classList.contains("open"));
  const current = one("#menu [aria-current]");
  if (current && current.offsetParent) menu.scrollTop = current.offsetTop - menu.clientHeight / 2;

  // Copy buttons
  for (const block of all(".code.code")) {
    const button = document.createElement("button");
    button.className = "copy";
    button.textContent = "Copy";
    button.onclick = async () => {
      try { await navigator.clipboard.writeText(block.querySelector("code").textContent); button.textContent = "Copied"; } catch { button.textContent = "Not copied"; }
      setTimeout(() => { button.textContent = "Copy"; }, 1500);
    };
    block.append(button);
  }

  // The section that is on screen
  const links = all(".sections a"), heads = links.map((a) => document.getElementById(decodeURIComponent(a.hash.slice(1))));
  if (links.length) {
    let waiting = false;
    const follow = () => {
      waiting = false;
      const end = innerHeight + scrollY >= document.body.scrollHeight - 2;
      let now = -1;
      heads.forEach((h, i) => { if (h && h.getBoundingClientRect().top < 130) now = i; });
      if (end && scrollY > 0) now = links.length - 1;
      links.forEach((a, i) => a.classList.toggle("now", i === now));
    };
    addEventListener("scroll", () => { if (!waiting) { waiting = true; requestAnimationFrame(follow); } }, { passive: true });
    follow();
  }

  // Search
  const box = one("dialog.search"), input = box.querySelector("input"), count = box.querySelector(".count"), list = box.querySelector(".results");
  let index = null, chosen = 0;
  const load = () => {
    if (index) return;
    index = [];
    const script = document.createElement("script");
    script.src = "search.js";
    script.onload = () => {
      index = window.searchIndex.map(([title, place, url, text]) => ({ title, place, url, text, t: title.toLowerCase(), x: text.toLowerCase(), p: place.toLowerCase() }));
      search();
    };
    script.onerror = () => { index = null; count.textContent = "The search couldn't be loaded. Reload the page to try again."; };
    document.head.append(script);
  };
  const letter = /[a-z0-9_]/i;
  // 3: the whole word, 2: the start of a word, 1: somewhere inside, 0: not there
  const match = (text, word) => {
    let best = 0;
    for (let at = text.indexOf(word); at >= 0 && best < 3; at = text.indexOf(word, at + 1)) {
      const start = at === 0 || !letter.test(text[at - 1]) || !letter.test(word[0]);
      const end = at + word.length === text.length || !letter.test(text[at + word.length]);
      best = Math.max(best, start && end ? 3 : start ? 2 : 1);
    }
    return best;
  };
  const score = (entry, words, phrase, names) => {
    let sum = entry.t === phrase ? 200 : 0;
    if (words.length > 1) sum += entry.t.includes(phrase) ? 60 : entry.x.includes(phrase) ? 25 : 0;
    for (const word of words) {
      const title = match(entry.t, word), text = match(entry.x, word), place = match(entry.p, word);
      if (!title && !text && !place) return 0;
      sum += [0, 12, 45, 80][title] + [0, 1, 4, 10][text] + (place > 1 ? 4 : 0);
    }
    for (const name of names) if (match(entry.title, name) === 3) sum += 40;
    if (entry.url.startsWith("instructions.html#row-0x")) sum -= 15;  // whoever looks for TON wants the element before its code
    return sum - Math.min(entry.t.length, 80) / 10;  // a short title fits better than a long one
  };
  const safe = (text) => text.replace(/[&<>]/g, (c) => ({ "&": "&amp;", "<": "&lt;", ">": "&gt;" })[c]);
  const mark = (text, words) => {
    const pattern = new RegExp(words.map((w) => w.replace(/[.*+?^${}()|[\]\\]/g, "\\$&")).sort((a, b) => b.length - a.length).join("|"), "gi");
    let out = "", at = 0;
    for (const m of text.matchAll(pattern)) { out += `${safe(text.slice(at, m.index))}<mark>${safe(m[0])}</mark>`; at = m.index + m[0].length; }
    return out + safe(text.slice(at));
  };
  const excerpt = (entry, words) => {
    const places = words.map((w) => entry.x.indexOf(w)).filter((at) => at >= 0);
    let from = Math.max(0, (places.length ? Math.min(...places) : 0) - 50);
    if (from) from = entry.text.indexOf(" ", from) + 1;
    return (from ? "… " : "") + entry.text.slice(from, from + 150) + (entry.text.length > from + 150 ? " …" : "");
  };
  const choose = (n) => {
    const rows = all("a", list);
    if (!rows.length) return;
    chosen = (n + rows.length) % rows.length;
    rows.forEach((a, i) => a.classList.toggle("now", i === chosen));
    rows[chosen].scrollIntoView({ block: "nearest" });
  };
  const search = () => {
    const phrase = input.value.trim().toLowerCase().replace(/\s+/g, " "), words = [...new Set(phrase.split(" ").filter(Boolean))];
    list.textContent = "";
    count.textContent = "";
    if (!words.length || !index?.length) return;
    const names = input.value.match(/\b[A-Z][A-Z0-9_]+\b/g) ?? [];  // in capitals, AND is an element and not a word
    const found = index.map((entry) => ({ entry, s: score(entry, words, phrase, names) })).filter((f) => f.s > 0).sort((a, b) => b.s - a.s);
    count.textContent = found.length ? `${found.length} ${found.length === 1 ? "result" : "results"}${found.length > 25 ? ", the best 25 shown" : ""}` : "Nothing found. Try fewer or shorter words.";
    list.innerHTML = found.slice(0, 25).map(({ entry }) => `<li><a href="${entry.url}"><b>${mark(entry.title, words)}</b><small>${safe(entry.place)}</small><p>${mark(excerpt(entry, words), words)}</p></a></li>`).join("");
    list.scrollTop = 0;
    choose(0);
  };
  const openSearch = () => { load(); if (!box.open) box.showModal(); input.select(); };
  one(".open-search").onclick = openSearch;
  input.oninput = search;
  box.addEventListener("click", (e) => { if (e.target === box || e.target.closest("a")) box.close(); });
  box.addEventListener("keydown", (e) => {
    if (e.key === "ArrowDown" || e.key === "ArrowUp") { e.preventDefault(); choose(chosen + (e.key === "ArrowDown" ? 1 : -1)); }
    if (e.key === "Enter" && e.target === input) { e.preventDefault(); list.querySelector("a.now")?.click(); }
  });
  addEventListener("keydown", (e) => {
    const typing = /^(INPUT|TEXTAREA|SELECT)$/.test(document.activeElement?.tagName);
    if ((e.key === "/" && !typing && !e.ctrlKey && !e.metaKey && !e.altKey) || (e.key.toLowerCase() === "k" && (e.ctrlKey || e.metaKey))) { e.preventDefault(); openSearch(); }
    if (e.key === "Escape" && menu.classList.contains("open")) showMenu(false);
  });
})();
