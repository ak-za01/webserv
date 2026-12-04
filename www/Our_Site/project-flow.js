(() => {
  const board = document.getElementById("execution-flow");
  const flow = board.closest(".flow-section");
  const reducedMotion = window.matchMedia("(prefers-reduced-motion: reduce)");
  const nodes = Array.from(board.querySelectorAll(".flow-node"));
  const members = Array.from(document.querySelectorAll(".member"));
  const status = document.getElementById("flow-selection");
  const prompt = status.textContent;
  const scrollDuration = 1000;
  let scrollFrame = 0;
  const work = {
    mdakni: "Network I/O and the event loop",
    anktiri: "Configuration, HTTP parsing and response formatting",
    aakritah: "Routing, files, sessions and CGI"
  };

  function cancelScroll() {
    cancelAnimationFrame(scrollFrame);
    scrollFrame = 0;
  }

  for (const event of ["wheel", "pointerdown", "keydown", "webserv:tab-change"]) {
    document.addEventListener(event, cancelScroll, { passive: true });
  }

  function scrollToMatch(firstMatch) {
    const scroller = document.documentElement.classList.contains("display-scroll")
      ? document.body : document.scrollingElement;
    const start = scroller.scrollTop;
    const height = scroller.clientHeight;
    const headingTop = flow.getBoundingClientRect().top;
    const margin = parseFloat(getComputedStyle(flow).scrollMarginBlockStart);
    const match = firstMatch.getBoundingClientRect();
    const showHeading = margin + match.bottom - headingTop <= height;
    const offset = showHeading ? headingTop - margin : (match.top + match.bottom - height) / 2;
    const end = Math.max(0, Math.min(start + offset, scroller.scrollHeight - height));

    if (reducedMotion.matches || Math.abs(end - start) < 1) {
      scroller.scrollTop = end;
      return;
    }

    const startTime = performance.now();
    function animate(now) {
      const progress = Math.max(0, Math.min((now - startTime) / scrollDuration, 1));
      const eased = progress * progress * (3 - 2 * progress);
      scroller.scrollTop = start + (end - start) * eased;
      scrollFrame = progress === 1 ? 0 : requestAnimationFrame(animate);
    }
    scrollFrame = requestAnimationFrame(animate);
  }

  for (const node of nodes) {
    if (!node.dataset.owners) continue;
    const credit = document.createElement("span");
    credit.className = "visually-hidden";
    credit.textContent = " · " + node.dataset.owners.split(" ").join(" and ");
    node.append(credit);
  }

  for (const member of members) {
    member.addEventListener("click", () => {
      cancelScroll();
      const owner = member.getAttribute("aria-pressed") === "true" ? "" : member.dataset.member;
      for (const button of members) {
        button.setAttribute("aria-pressed", String(button.dataset.member === owner));
      }
      board.classList.toggle("has-selection", Boolean(owner));
      for (const node of nodes) {
        const owners = node.dataset.owners?.split(" ") || [];
        node.classList.toggle("is-match", owners.includes(owner));
      }
      status.textContent = owner ? owner + " · " + work[owner] + ". Select again to clear." : prompt;

      const firstMatch = board.querySelector(".is-match");
      if (firstMatch) scrollToMatch(firstMatch);
    });
  }

  const wires = board.querySelector(".flow-wires");
  const links = document.getElementById("flow-links");

  function drawLinks() {
    const frame = wires.getBoundingClientRect();
    if (!frame.width) return;
    const boxes = {};
    for (const node of nodes) {
      const rect = node.getBoundingClientRect();
      boxes[node.id] = {
        left: rect.left - frame.left, right: rect.right - frame.left,
        top: rect.top - frame.top, bottom: rect.bottom - frame.top,
        x: rect.left - frame.left + rect.width / 2,
        y: rect.top - frame.top + rect.height / 2
      };
    }

    const drawing = document.createDocumentFragment();

    function path(d, arrow = true) {
      const edge = document.createElementNS(wires.namespaceURI, "path");
      edge.setAttribute("d", d);
      edge.setAttribute("class", "edge");
      if (arrow) edge.setAttribute("marker-end", "url(#flow-arrow)");
      drawing.append(edge);
    }

    function label(x, y, value) {
      const text = document.createElementNS(wires.namespaceURI, "text");
      text.setAttribute("x", x);
      text.setAttribute("y", y);
      text.textContent = value;
      drawing.append(text);
    }

    function across(from, to) {
      const a = boxes[from], b = boxes[to];
      const forwards = a.x < b.x;
      const start = forwards ? a.right : a.left;
      const end = forwards ? b.left - 2 : b.right + 2;
      path(`M${start} ${a.y} H${end}`);
    }

    function down(from, to, caption) {
      const a = boxes[from], b = boxes[to];
      const mid = (a.bottom + b.top) / 2;
      path(`M${a.x} ${a.bottom} V${mid} H${b.x} V${b.top - 2}`);
      if (caption) label(b.x + 5, mid - 3, caption);
    }

    function turnInto(from, to) {
      const a = boxes[from], b = boxes[to];
      const end = a.x < b.x ? b.left - 2 : b.right + 2;
      const start = a.y < b.y ? a.bottom : a.top;
      path(`M${a.x} ${start} V${b.y} H${end}`);
    }

    across("boot", "config");
    across("config", "listen");
    down("listen", "poll");
    down("poll", "receive");
    down("receive", "parse");
    down("parse", "request-state");
    across("request-state", "parse-error");
    across("request-state", "more-bytes");
    turnInto("more-bytes", "poll");
    down("request-state", "route", "Complete");
    down("route", "route-action");
    across("route-action", "early-reply");
    across("route-action", "file-target");
    down("route-action", "cgi-start", "CGI");
    down("cgi-start", "cgi-io");
    down("cgi-io", "serialize");
    turnInto("file-target", "serialize");

    // Parser errors and direct replies share a path to response formatting.
    const rail = 6;
    const error = boxes["parse-error"], direct = boxes["early-reply"], response = boxes.serialize;
    path(`M${direct.left} ${direct.y} H${rail}`, false);
    path(`M${error.left} ${error.y} H${rail} V${response.y} H${response.left - 2}`);

    down("serialize", "send-bytes");
    down("send-bytes", "finish-client");
    links.replaceChildren(drawing);
  }

  new ResizeObserver(drawLinks).observe(board);
  document.fonts.ready.then(drawLinks);
})();
