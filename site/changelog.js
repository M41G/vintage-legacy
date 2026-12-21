// Changelog: the commits in changelog-data.js as one forum-style post per day (newest first and open), each
// day's commits gathered under the area their subject names ("Menu: ..."), so a day reads as a short table.
(function () {
  var host = document.getElementById("changelog-posts");
  if (!host) return;
  if (!window.VINTAGE_CHANGELOG) {
    host.querySelector(".note").textContent = "The changelog could not be loaded.";
    return;
  }
  var AVATAR = "https://github.com/M41G.png?size=96";
  var MONTHS = ["Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"];
  var AREA_LIMIT = 40; // "Menu: ..." names an area; a colon deep in a sentence does not
  var NO_AREA = "General";

  function el(tag, className, text) {
    var node = document.createElement(tag);
    if (className) node.className = className;
    if (text != null) node.textContent = text;
    return node;
  }

  // days, newest first; in each, areas in the order they first appear, each with its commits
  var days = [];
  window.VINTAGE_CHANGELOG.forEach(function (commit) {
    var day = days.find(function (d) { return d.date === commit.d; }); // a rebased commit can sit out of date order
    if (!day) days.push(day = { date: commit.d, count: 0, fixes: 0, areas: [] });
    var cut = commit.s.indexOf(": ");
    var named = cut > 0 && cut <= AREA_LIMIT && !/^(Fix|Revert)\b/.test(commit.s); // a verb is not an area
    var name = named ? commit.s.slice(0, cut) : NO_AREA;
    var text = named ? commit.s.slice(cut + 2) : commit.s;
    var area = day.areas.find(function (a) { return a.name === name; });
    if (!area) day.areas.push(area = { name: name, entries: [] });
    var lead = /^\S*\./.test(text) ? text : text.charAt(0).toUpperCase() + text.slice(1); // "play.ps1" stays a file name
    area.entries.push({ kind: commit.k, time: commit.t, text: lead, points: commit.b });
    ++day.count;
    if (commit.k === "fix") ++day.fixes;
  });

  function button(className) {
    var node = el("button", className);
    node.type = "button";
    return node;
  }

  // Makes `box` a head that folds `body` open and shut. The height is eased in the stylesheet (.fold). Once shut,
  // the body is hidden "until found": it takes no keyboard focus, yet the page's find still reaches it and opens it.
  function fold(box, head, body, open) {
    var shell = el("div", "fold"), inner = el("div", "fold-in");
    function set(state) {
      box.classList.toggle("open", state);
      head.setAttribute("aria-expanded", state);
      if (state) inner.removeAttribute("hidden");
    }
    head.addEventListener("click", function () { set(!box.classList.contains("open")); });
    inner.addEventListener("beforematch", function () { set(true); });
    shell.addEventListener("transitionend", function (e) {
      if (e.target === shell && !box.classList.contains("open")) inner.setAttribute("hidden", "until-found");
    });
    set(open);
    if (!open) inner.setAttribute("hidden", "until-found");
    inner.append(body);
    shell.append(inner);
    box.append(head, shell);
    return box;
  }

  // "15:42" as "3:42 PM"
  function clock(time) {
    var parts = time.split(":"), hour = Number(parts[0]);
    var node = el("time", "log-time", (hour % 12 || 12) + ":" + parts[1] + (hour < 12 ? " AM" : " PM"));
    node.dateTime = time;
    return node;
  }

  function entry(e) {
    var item = el("li", "log-" + e.kind);
    if (!e.points.length) {
      var plain = el("div", "log-line");
      plain.append(el("span", null, e.text), clock(e.time));
      return item.append(plain), item;
    }
    var line = button("log-line"), points = el("ul", "log-points");
    line.append(el("span", null, e.text), clock(e.time), el("span", "log-arrow"));
    e.points.forEach(function (point) { points.append(el("li", null, point)); });
    return fold(item, line, points, false);
  }

  host.textContent = "";
  var legend = document.querySelector(".log-legend");
  if (legend) legend.hidden = false;

  // the totals under the heading: every commit listed, then how many changed something and how many fixed something
  var stats = document.querySelector(".log-stats");
  if (stats) {
    var total = window.VINTAGE_CHANGELOG.length;
    var fixes = window.VINTAGE_CHANGELOG.filter(function (c) { return c.k === "fix"; }).length;
    [[total, total === 1 ? "commit" : "commits", "log-total"], [total - fixes, total - fixes === 1 ? "change" : "changes", "log-change"],
     [fixes, fixes === 1 ? "fix" : "fixes", "log-fix"]].forEach(function (part) {
      var item = el("span", part[2]);
      item.append(el("strong", null, String(part[0])), " " + part[1]);
      stats.append(item);
    });
    stats.hidden = false;
  }
  days.forEach(function (day, index) {
    var avatar = el("img", "post-avatar");
    avatar.src = AVATAR;
    avatar.alt = "";
    avatar.loading = "lazy";
    avatar.onerror = function () { avatar.style.visibility = "hidden"; }; // offline: keep the layout, drop the broken image
    var date = day.date.split("-"), when = el("time", null, MONTHS[date[1] - 1] + " " + Number(date[2]) + ", " + date[0]);
    when.dateTime = day.date;
    var head = button("post-head");
    // the day's changes and fixes beside the badge, dotted like the rows (a part with none is left out)
    var tally = el("span", "post-tally"), changes = day.count - day.fixes;
    [[changes, changes === 1 ? "change" : "changes", "log-change"], [day.fixes, day.fixes === 1 ? "fix" : "fixes", "log-fix"]]
      .forEach(function (part) { if (part[0]) tally.append(el("span", part[2], part[0] + " " + part[1])); });
    head.append(avatar, el("strong", "post-name", "prompter"), el("span", "post-role", "Developer"), tally,
                when,
                el("span", "post-count", day.count + (day.count === 1 ? " commit" : " commits")),
                el("span", "post-arrow"));

    var log = el("div", "log");
    day.areas.forEach(function (area) {
      var group = el("div", "log-group"), list = el("ul", "log-list");
      area.entries.forEach(function (e) { list.append(entry(e)); });
      group.append(el("h3", "log-area", area.name), list);
      log.append(group);
    });

    host.append(fold(el("article", "post"), head, log, index === 0));
  });
})();
