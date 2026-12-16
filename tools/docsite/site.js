// inkwell docs: the one script (#392). A classic script, no modules and no fetch, so every page works
// when opened from disk (file://) as well as from a server. Each page's head script has already set
// data-theme on the html element, before the first paint.
(function () {
  "use strict";
  var doc = document, root = doc.documentElement;
  // The site's root: the search index and the results' links resolve against this script's URL.
  var base = doc.currentScript.src;

  // ------------------------------------------------------------------ mode
  // ?mode= (links, screenshots), then the saved choice, then "system", which follows the system's
  // setting as it changes. data-theme is always "light" or "dark".
  var systemDark = matchMedia("(prefers-color-scheme: dark)");
  var asked = /[?&]mode=(light|dark|system)(?:&|$)/.exec(location.search);
  var mode = asked ? asked[1] : null;
  if (!mode) {
    try { mode = localStorage.getItem("iw-mode"); } catch (e) {}
    if (mode !== "light" && mode !== "dark") mode = "system";
  }
  var modeItems = [].slice.call(doc.querySelectorAll("[data-mode-choice]"));

  function applyMode() {
    root.dataset.theme = mode === "system" ? (systemDark.matches ? "dark" : "light") : mode;
    modeItems.forEach(function (b) { b.setAttribute("aria-checked", String(b.dataset.modeChoice === mode)); });
  }
  function pickMode(m) {
    mode = m;
    try { localStorage.setItem("iw-mode", m); } catch (e) {}
    // A ?mode= left in the address would override the saved choice on a reload.
    if (asked) {
      asked = null;
      try {
        var url = new URL(location.href);
        url.searchParams.delete("mode");
        history.replaceState(history.state, "", url.href);
      } catch (e) {}
    }
    applyMode();
  }
  systemDark.addEventListener("change", function () { if (mode === "system") applyMode(); });
  applyMode();

  // The themes of #393 plug in here. tools/theme_table writes their table to themes.js
  // (self.IW_THEMES), which loads through a script element the first time the menu opens; the head
  // script keeps "iw-theme" (the id) and "iw-theme-rows" (its colors). Until then the menu holds the
  // mode row only.
  var themes = [];

  // ------------------------------------------------------------------ the palette menu
  var palette = doc.querySelector("[data-palette]"), menu = doc.getElementById("palette-menu");

  function menuItems() { return [].slice.call(menu.querySelectorAll('[role^="menuitem"]')); }
  function setMenu(open, focusButton) {
    menu.hidden = !open;
    palette.setAttribute("aria-expanded", String(open));
    if (open) (menu.querySelector('[aria-checked="true"]') || menuItems()[0]).focus();
    else if (focusButton) palette.focus();
  }

  palette.addEventListener("click", function () { setMenu(menu.hidden, false); });
  // A click or Space picks a mode and keeps the menu open, to compare; Enter picks and closes it.
  menu.addEventListener("click", function (e) {
    var b = e.target.closest("[data-mode-choice]");
    if (b) pickMode(b.dataset.modeChoice);
  });
  menu.addEventListener("keydown", function (e) {
    var items = menuItems(), n = items.length, i = items.indexOf(doc.activeElement);
    switch (e.key) {
      case "ArrowDown": case "ArrowRight": i = (i + 1) % n; break;
      case "ArrowUp": case "ArrowLeft": i = i < 0 ? n - 1 : (i + n - 1) % n; break;
      case "Home": i = 0; break;
      case "End": i = n - 1; break;
      case "Enter":
        e.preventDefault();
        if (items[i] && items[i].dataset.modeChoice) pickMode(items[i].dataset.modeChoice);
        setMenu(false, true);
        return;
      case "Escape":
        e.preventDefault();
        setMenu(false, true);
        return;
      case "Tab":
        setMenu(false, false);
        return;
      default:
        return;
    }
    e.preventDefault();
    items[i].focus();
  });

  // ------------------------------------------------------------------ the page tree
  // Below 768 px the menu button opens the tree over the page.
  var side = doc.getElementById("side"), menuBtn = doc.querySelector("[data-menu]");

  function sideOpen() { return root.classList.contains("side-open"); }
  function setSide(open, focusButton) {
    root.classList.toggle("side-open", open);
    menuBtn.setAttribute("aria-expanded", String(open));
    if (!open && focusButton) menuBtn.focus();
  }

  menuBtn.addEventListener("click", function () { setSide(!sideOpen(), false); });
  matchMedia("(min-width: 768px)").addEventListener("change", function (e) { if (e.matches && sideOpen()) setSide(false, false); });

  var current = side.querySelector('[aria-current="page"]');
  if (current) side.scrollTop = current.offsetTop - side.clientHeight / 3;

  // ------------------------------------------------------------------ copy
  function copyText(text) {
    if (navigator.clipboard && window.isSecureContext) return navigator.clipboard.writeText(text);
    var ta = doc.createElement("textarea");
    ta.value = text;
    ta.setAttribute("readonly", "");
    ta.style.cssText = "position:fixed;opacity:0";
    doc.body.appendChild(ta);
    ta.select();
    var ok = doc.execCommand("copy");
    ta.remove();
    return ok ? Promise.resolve() : Promise.reject(new Error("copy"));
  }
  function copied(button) {
    button.classList.add("copied");
    button.setAttribute("aria-label", "Copied");
    clearTimeout(button.iwTimer);
    button.iwTimer = setTimeout(function () {
      button.classList.remove("copied");
      button.setAttribute("aria-label", "Copy code");
    }, 1600);
  }

  // ------------------------------------------------------------------ lightbox
  var lb = null, lbImg = null, lbCap = null, lbTrigger = null;
  function ensureLightbox() {
    if (lb) return lb;
    lb = doc.createElement("dialog");
    lb.className = "lightbox";
    lb.setAttribute("aria-label", "Zoomed image");
    var frame = doc.createElement("div");
    frame.className = "lightbox-frame";
    var closeBtn = doc.createElement("button");
    closeBtn.className = "lightbox-close";
    closeBtn.type = "button";
    closeBtn.setAttribute("aria-label", "Close zoomed image");
    closeBtn.textContent = "\u00d7";
    lbImg = doc.createElement("img");
    lbImg.className = "lightbox-img";
    lbImg.alt = "";
    frame.appendChild(closeBtn);
    frame.appendChild(lbImg);
    lbCap = doc.createElement("p");
    lbCap.className = "lightbox-cap";
    lb.appendChild(frame);
    lb.appendChild(lbCap);
    doc.body.appendChild(lb);
    closeBtn.addEventListener("click", function () { lb.close(); });
    lbImg.addEventListener("click", function () { lb.close(); });
    lb.addEventListener("click", function (e) { if (e.target === lb) lb.close(); });
    lb.addEventListener("close", function () {
      if (lbTrigger) {
        lbTrigger.focus();
        lbTrigger = null;
      }
    });
    return lb;
  }
  function closeLightbox(restoreFocus) {
    if (!lb || !lb.open) return;
    if (!restoreFocus) lbTrigger = null;
    lb.close();
  }
  function openLightbox(img) {
    if (!menu.hidden) setMenu(false, false);
    if (sideOpen()) setSide(false, false);
    ensureLightbox();
    lbTrigger = img;
    lbImg.src = img.currentSrc || img.src;
    lbImg.alt = img.alt || "";
    var fig = img.closest("figure");
    var cap = fig && fig.querySelector("figcaption") ? fig.querySelector("figcaption").textContent : img.alt;
    lbCap.textContent = cap || "";
    lbCap.hidden = !cap;
    if (!lb.open) lb.showModal();
  }
  [].slice.call(doc.querySelectorAll(".stage img, .shots img")).forEach(function (img) {
    img.tabIndex = 0;
    img.setAttribute("role", "button");
    img.setAttribute("aria-label", img.alt ? "Zoom image: " + img.alt : "Zoom image");
  });

  // ------------------------------------------------------------------ clicks and keys
  doc.addEventListener("click", function (e) {
    var t = e.target;
    if (!menu.hidden && !t.closest(".palette")) setMenu(false, false);
    // A click outside the open tree, or on one of its links, closes it.
    if (sideOpen() && !t.closest("[data-menu]") && (!t.closest("#side") || t.closest("a"))) setSide(false, false);
    var copy = t.closest(".copy");
    if (copy) {
      // The code as shown.
      copyText(copy.closest(".code").querySelector("pre").textContent).then(function () { copied(copy); }, function () {});
      return;
    }
    var shot = t.closest(".stage img, .shots img");
    if (shot) openLightbox(shot);
  });
  doc.addEventListener("keydown", function (e) {
    if (e.key === "Escape" && sideOpen()) setSide(false, true);
    if ((e.key === "Enter" || e.key === " ") && e.target.matches && e.target.matches(".stage img, .shots img")) {
      e.preventDefault();
      openLightbox(e.target);
    }
  });

  // ------------------------------------------------------------------ "On this page"
  var tocLinks = [].slice.call(doc.querySelectorAll(".toc ul a"));
  var heads = tocLinks.map(function (a) { return doc.getElementById(decodeURIComponent(a.hash.slice(1))); });
  function spy() {
    var on = 0;
    for (var i = 0; i < heads.length; i++)
      if (heads[i] && heads[i].getBoundingClientRect().top <= 96) on = i;
    if (innerHeight + scrollY >= root.scrollHeight - 2) on = heads.length - 1;
    tocLinks.forEach(function (a, i) { a.classList.toggle("on", i === on); });
  }
  var spyQueued = false;
  addEventListener("scroll", function () {
    if (spyQueued) return;
    spyQueued = true;
    requestAnimationFrame(function () { spyQueued = false; spy(); });
  }, {passive: true});
  if (tocLinks.length) spy();

  // ------------------------------------------------------------------ search
  // search-index.js sets self.IW_SEARCH = {v, pages: [[url, title, section]], entries: [[page, anchor,
  // kind, title, text]]} (tools/docsite/search.cpp). It loads through a script element the first time
  // the dialog opens: fetch() cannot read files from disk.
  var dlg = doc.querySelector(".search-dlg");
  if (!dlg) return;
  var input = dlg.querySelector("input"), list = dlg.querySelector(".results");
  // Each kind: its group's name, its icon and the most results it shows.
  var KINDS = [["Pages", "i-file-text", 5], ["Sections", "i-hash", 6], ["API", "i-braces", 6],
      ["Compiler errors", "i-octagon-x", 4]];
  var loading = false, items = [], sel = -1;

  function load() {
    if (self.IW_SEARCH || loading) return;
    loading = true;
    var s = doc.createElement("script");
    s.src = new URL("search-index.js", base).href;
    s.onload = render;
    s.onerror = function () {
      loading = false;
      list.innerHTML = '<li class="empty">The search index did not load. Rebuild the site.</li>';
    };
    doc.head.appendChild(s);
  }

  function openSearch(q) {
    closeLightbox(false);
    if (!menu.hidden) setMenu(false, false);
    if (sideOpen()) setSide(false, false);
    if (!dlg.open) dlg.showModal();
    input.value = q;
    input.focus();
    load();
    render();
  }

  function esc(s) {
    return s.replace(/[&<>"]/g, function (c) { return {"&": "&amp;", "<": "&lt;", ">": "&gt;", '"': "&quot;"}[c]; });
  }
  // Wraps each match of a search term in <mark>.
  function mark(s, terms) {
    var low = s.toLowerCase(), hits = [], out = "", at = 0;
    terms.forEach(function (t) {
      for (var i = low.indexOf(t); i >= 0; i = low.indexOf(t, i + t.length)) hits.push([i, i + t.length]);
    });
    hits.sort(function (a, b) { return a[0] - b[0]; });
    hits.forEach(function (h) {
      if (h[0] < at) return;
      out += esc(s.slice(at, h[0])) + "<mark>" + esc(s.slice(h[0], h[1])) + "</mark>";
      at = h[1];
    });
    return out + esc(s.slice(at));
  }
  // Every term must match. A title match beats a page title match, which beats a text match; a match
  // at the start of the title or of a word ranks higher, and shorter titles win ties.
  function score(e, pageTitle, q, terms) {
    var title = e[3].toLowerCase(), page = pageTitle.toLowerCase(), text = e[4].toLowerCase(), s = 0;
    for (var i = 0; i < terms.length; i++) {
      var t = terms[i], at = title.indexOf(t);
      if (at === 0) s += 8;
      else if (at > 0) s += /[\s_:.(<'-]/.test(title[at - 1]) ? 6 : 3;
      else if (e[2] && page.indexOf(t) >= 0) s += 2;
      else if (text.indexOf(t) >= 0) s += 1;
      else return 0;
    }
    if (title === q) s += 12;
    return s * 100 - Math.min(title.length, 99);
  }

  function render() {
    var idx = self.IW_SEARCH, raw = input.value.trim(), q = raw.toLowerCase();
    items = [];
    sel = -1;
    input.removeAttribute("aria-activedescendant");
    if (!idx) { list.innerHTML = '<li class="empty">Loading the index</li>'; return; }
    if (!q) {
      list.innerHTML = '<li class="empty">Search ' + idx.entries.length.toLocaleString("en-US") +
          " pages, sections, API symbols and compiler errors.</li>";
      return;
    }
    var terms = q.split(/\s+/), groups = KINDS.map(function () { return []; });
    idx.entries.forEach(function (e) {
      var s = score(e, idx.pages[e[0]][1], q, terms);
      if (s > 0) groups[e[2]].push([s, e]);
    });
    var html = "", n = 0;
    groups.forEach(function (g, k) {
      if (!g.length) return;
      g.sort(function (a, b) { return b[0] - a[0]; });
      html += '<li class="group" role="presentation">' + KINDS[k][0] + "</li>";
      g.slice(0, KINDS[k][2]).forEach(function (r) {
        var e = r[1], p = idx.pages[e[0]];
        var href = new URL(p[0] + (e[1] ? "#" + encodeURIComponent(e[1]) : ""), base).href;
        // Under a page, its place in the tree; under the rest, their page.
        var sub = [k ? p[1] : p[2], e[4]].filter(Boolean).join(" \u00b7 ");
        html += '<li role="presentation"><a id="search-hit-' + n++ + '" role="option" aria-selected="false" href="' +
            esc(href) + '"><svg class="i" aria-hidden="true"><use href="#' + KINDS[k][1] + '"/></svg><b>' + mark(e[3], terms) +
            "</b><small>" + mark(sub, terms) + "</small></a></li>";
      });
    });
    list.innerHTML = html || '<li class="empty">No results for \u201c' + esc(raw) + "\u201d</li>";
    items = [].slice.call(list.querySelectorAll("a"));
    select(0);
  }

  function select(i) {
    if (items[sel]) items[sel].setAttribute("aria-selected", "false");
    sel = i;
    if (!items[sel]) { input.removeAttribute("aria-activedescendant"); return; }
    items[sel].setAttribute("aria-selected", "true");
    items[sel].scrollIntoView({block: "nearest"});
    input.setAttribute("aria-activedescendant", items[sel].id);
  }

  input.addEventListener("input", render);
  dlg.addEventListener("keydown", function (e) {
    if ((e.key === "ArrowDown" || e.key === "ArrowUp") && items.length) {
      e.preventDefault();
      select((sel + (e.key === "ArrowDown" ? 1 : items.length - 1)) % items.length);
    } else if (e.key === "Enter" && items[sel]) {
      e.preventDefault();
      dlg.close();
      location.href = items[sel].href;
    }
  });
  list.addEventListener("mousemove", function (e) {
    var a = e.target.closest("a");
    if (a && a !== items[sel]) select(items.indexOf(a));
  });
  list.addEventListener("click", function (e) { if (e.target.closest("a")) dlg.close(); });
  // A click on the backdrop lands on the dialog element itself.
  dlg.addEventListener("click", function (e) { if (e.target === dlg) dlg.close(); });

  doc.addEventListener("click", function (e) { if (e.target.closest("[data-search-open]")) openSearch(""); });
  doc.addEventListener("keydown", function (e) {
    var typing = /^(INPUT|TEXTAREA|SELECT)$/.test(e.target.tagName) || e.target.isContentEditable;
    if ((e.key === "k" || e.key === "K") && (e.ctrlKey || e.metaKey) && !e.altKey) {
      e.preventDefault();
      if (dlg.open) dlg.close();
      else openSearch("");
    } else if (e.key === "/" && !typing && !dlg.open && !(lb && lb.open)) {
      e.preventDefault();
      openSearch("");
    }
  });

  // ?search=text opens the dialog with a query: a link can share a search.
  var query = /[?&]search=([^&#]*)/.exec(location.search);
  if (query) {
    try { openSearch(decodeURIComponent(query[1].replace(/\+/g, " "))); } catch (e) {}
  }
})();
