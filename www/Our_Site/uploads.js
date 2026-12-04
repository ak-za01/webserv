(() => {
  const byId = id => document.getElementById(id);
  const explorer = byId("upload-explorer");
  const root = new URL(explorer.dataset.directory, location.origin);
  const uploadRoute = new URL(explorer.dataset.uploadRoute, location.origin);
  const results = byId("upload-results");
  const entriesList = byId("upload-entries");
  const viewToggle = byId("upload-view-toggle");
  const dialog = byId("upload-preview");
  const previewContent = byId("upload-preview-content");
  const previewActions = byId("upload-preview-actions");
  const collator = new Intl.Collator(undefined, { numeric: true, sensitivity: "base" });
  const imageExtensions = new Set(["apng", "avif", "bmp", "gif", "ico", "jpeg", "jpg", "png", "webp"]);
  const textExtensions = new Set(["c", "conf", "cpp", "css", "csv", "h", "hpp", "htm", "html", "ini",
    "js", "jsx", "log", "md", "py", "sh", "svg", "toml", "ts", "txt", "xml", "yaml", "yml"]);
  const previewLimit = 256 * 1024;
  let directory = root;
  let entries = [];
  let listing;
  let preview;
  let gallery = false;

  function element(tag, className, text) {
    const node = document.createElement(tag);
    if (className) node.className = className;
    if (text !== undefined) node.textContent = text;
    return node;
  }

  function button(label, action) {
    const control = element("button", "", label);
    control.type = "button";
    control.addEventListener("click", action);
    return control;
  }

  function within(url, base) {
    return url.origin === base.origin && url.pathname.startsWith(base.pathname) &&
      !/%(?:2f|0[0-9a-f]|1[0-9a-f]|7f)/i.test(url.pathname);
  }

  function fetchResource(url, signal, redirect = "error") {
    return fetch(url, {
      cache: "no-store",
      mode: "same-origin",
      redirect,
      signal: AbortSignal.any([signal, AbortSignal.timeout(15000)])
    });
  }

  function parseAutoindex(html, url) {
    const page = new DOMParser().parseFromString(html, "text/html");
    const [heading, list] = page.body.children;
    const rows = Array.from(list?.children ?? []);
    // Webserv autoindex emits only the directory heading and a list of links.
    if (page.doctype || page.head.children.length || page.body.children.length !== 2 ||
        heading?.tagName !== "H1" || heading.textContent.trim() !== "Index of " + decodeURIComponent(url.pathname) ||
        list?.tagName !== "UL" || rows.some(row =>
          row.tagName !== "LI" || row.children.length !== 1 || row.firstElementChild.tagName !== "A")) {
      return null;
    }

    const unique = new Map();
    for (const row of rows) {
      const link = row.firstElementChild;
      const href = link.getAttribute("href");
      if (!href) continue;
      let resource;
      try {
        resource = new URL(href, url);
      } catch {
        continue;
      }
      if (!within(resource, url) || resource.search || resource.hash) continue;

      const folder = resource.pathname.endsWith("/");
      const segment = resource.pathname.slice(url.pathname.length).replace(/\/$/, "");
      const name = link.textContent;
      if (!segment || segment.includes("/") || !name || name === "." || name === ".." || name === "../") continue;
      const dot = name.lastIndexOf(".");
      unique.set(resource.href, {
        name, folder, url: resource,
        extension: dot > 0 ? name.slice(dot + 1).toLowerCase() : ""
      });
    }
    return [...unique.values()];
  }

  async function inspectEntry(entry, signal) {
    if (entry.folder) return;

    try {
      // Webserv's listing omits type and metadata. A directory GET without its slash redirects.
      const response = await fetchResource(entry.url, signal, "manual");
      if (response.type === "opaqueredirect") {
        entry.folder = true;
        entry.url.pathname += "/";
      } else if (response.ok) {
        const size = response.headers.get("Content-Length");
        const modified = Date.parse(response.headers.get("Last-Modified"));
        if (size !== null && /^\d+$/.test(size) && Number.isSafeInteger(Number(size))) entry.size = Number(size);
        if (Number.isFinite(modified)) entry.modified = modified;
        entry.mime = response.headers.get("Content-Type")?.split(";", 1)[0].toLowerCase();
      }
      await response.body?.cancel();
    } catch {
      // Keep the name from autoindex if metadata is unavailable.
    }
  }

  function showStatus(title, detail = "") {
    byId("upload-status").hidden = !title;
    byId("upload-status-title").textContent = title;
    byId("upload-status-detail").textContent = detail;
  }

  function showListingError(status) {
    if (status === 403) {
      showStatus("Directory listing unavailable",
        "403 Forbidden. Directory listing may be disabled in the server configuration. You can still upload, retrieve and delete individual files using Request tester.");
    } else if (status === 404) {
      showStatus("Upload directory not found", "404 Not Found. Check the configured upload location or go up a directory.");
    } else if (status >= 500) {
      showStatus("Webserv could not list this directory", "HTTP " + status + ". Use Refresh to try again.");
    } else {
      showStatus("Directory listing unavailable", "Webserv returned HTTP " + status + ".");
    }
  }

  function renderLocation() {
    byId("upload-path").textContent = displayPath(directory.pathname);
    byId("upload-parent").disabled = directory.href === root.href;
    const breadcrumbs = byId("upload-breadcrumbs");
    breadcrumbs.replaceChildren();
    const segments = directory.pathname.slice(root.pathname.length).split("/").filter(Boolean);
    let path = root.pathname;
    for (const [index, segment] of ["", ...segments].entries()) {
      if (index) path += segment + "/";
      const here = new URL(path, root);
      const label = index ? displayPath(segment) : "Uploads";
      const crumb = here.href === directory.href ? element("span", "", label) :
        button(label, () => loadDirectory(here));
      if (here.href === directory.href) crumb.setAttribute("aria-current", "location");
      breadcrumbs.append(crumb);
    }
  }

  function displayPath(path) {
    try {
      return decodeURIComponent(path);
    } catch {
      return path;
    }
  }

  async function loadDirectory(url = directory) {
    if (!within(url, root) || !url.pathname.endsWith("/") || url.search || url.hash) return;
    listing?.abort();
    const controller = new AbortController();
    listing = controller;
    directory = url;
    renderLocation();
    results.hidden = true;
    viewToggle.disabled = true;
    entries = [];
    entriesList.replaceChildren();
    showStatus("Loading directory…");

    try {
      const response = await fetchResource(url, controller.signal);
      if (controller.signal.aborted) return;
      if (!response.ok) {
        showListingError(response.status);
        await response.body?.cancel();
        return;
      }
      const html = await response.text();
      if (controller.signal.aborted) return;
      const catalog = parseAutoindex(html, url);
      if (!catalog) {
        showStatus("Directory listing unavailable", "This URL returned a page instead of Webserv’s autoindex listing.");
        return;
      }
      for (let offset = 0; offset < catalog.length && !controller.signal.aborted; offset += 5) {
        await Promise.all(catalog.slice(offset, offset + 5).map(entry => inspectEntry(entry, controller.signal)));
      }
      if (controller.signal.aborted) return;
      entries = catalog.sort((a, b) => Number(b.folder) - Number(a.folder) || collator.compare(a.name, b.name));
      renderEntries();
      showStatus("");
      results.hidden = false;
      viewToggle.disabled = false;
    } catch (error) {
      if (controller.signal.aborted) return;
      showStatus("Could not load the upload directory", error.name === "TimeoutError" ?
        "The directory request timed out. Use Refresh to try again." :
        "The directory request failed. Check the connection and use Refresh to try again.");
    }
  }

  function kindOf(entry) {
    if (entry.folder) return "folder";
    if (imageExtensions.has(entry.extension)) return "image";
    if (entry.extension === "pdf" || entry.mime === "application/pdf") return "pdf";
    if (entry.extension === "json" || /(?:\+|\/)json$/.test(entry.mime ?? "")) return "json";
    if (textExtensions.has(entry.extension) || entry.mime?.startsWith("text/")) return "text";
    return "file";
  }

  function metadata(entry) {
    if (entry.folder) return ["Folder"];
    const values = [entry.extension ? "." + entry.extension : "File"];
    if (entry.size !== undefined) {
      values.push(entry.size >= 1024 ? (entry.size / 1024).toLocaleString(undefined, { maximumFractionDigits: 1 }) +
        " KiB" : entry.size.toLocaleString() + " B");
    }
    if (entry.modified !== undefined) values.push(new Date(entry.modified).toLocaleString());
    return values;
  }

  function icon(kind) {
    const label = { folder: "", image: "IMG", pdf: "PDF", json: "JSON", text: "TXT", file: "FILE" }[kind];
    const badge = element("span", "upload-icon upload-icon-" + kind, label);
    badge.setAttribute("aria-hidden", "true");
    return badge;
  }

  function downloadLink(entry) {
    const link = element("a", "upload-action", "Download");
    link.href = entry.url.href;
    link.download = entry.name;
    return link;
  }

  function prepareDeletion(entry) {
    document.dispatchEvent(new CustomEvent("webserv:prepare-request", {
      detail: { method: "DELETE", path: entry.url.pathname }
    }));
  }

  function renderEntry(entry) {
    const kind = kindOf(entry);
    const row = element("li", "upload-entry");
    const visual = element("div", "upload-visual");
    if (gallery && kind === "image") {
      const thumbnail = element("img");
      thumbnail.alt = "";
      thumbnail.loading = "lazy";
      thumbnail.decoding = "async";
      thumbnail.addEventListener("error", () => thumbnail.replaceWith(icon(kind)), { once: true });
      thumbnail.src = entry.url.href;
      visual.append(thumbnail);
    } else {
      visual.append(icon(kind));
    }

    const info = element("div", "upload-entry-info");
    const name = entry.folder ? button(entry.name, () => loadDirectory(entry.url)) : element("strong", "", entry.name);
    name.classList.add("upload-name");
    name.title = entry.name;
    info.append(name, element("small", "upload-meta", metadata(entry).join(" · ")));
    row.append(visual, info);
    if (!entry.folder) {
      const actions = element("div", "upload-actions");
      actions.setAttribute("aria-label", "Actions for " + entry.name);
      actions.setAttribute("role", "group");
      actions.append(
        button("Preview", () => showPreview(entry)),
        button("DELETE", () => prepareDeletion(entry))
      );
      row.append(actions);
    }
    return row;
  }

  function renderEntries() {
    const files = entries.filter(entry => !entry.folder).length;
    const folders = entries.length - files;
    byId("upload-count").textContent = files + (files === 1 ? " file" : " files") + " · " +
      folders + (folders === 1 ? " folder" : " folders");
    byId("upload-empty").hidden = entries.length > 0;
    entriesList.classList.toggle("is-gallery", gallery);
    entriesList.replaceChildren(...entries.map(renderEntry));
  }

  async function readPreview(response) {
    if (!response.body) return { text: "", truncated: false };
    const reader = response.body.getReader();
    const decoder = new TextDecoder();
    let remaining = previewLimit;
    let text = "";
    try {
      while (true) {
        const { value, done } = await reader.read();
        if (done) return { text: text + decoder.decode(), truncated: false };
        text += decoder.decode(value.subarray(0, remaining), { stream: true });
        if (value.length > remaining) {
          await reader.cancel();
          return { text: text + decoder.decode(), truncated: true };
        }
        remaining -= value.length;
      }
    } finally {
      reader.releaseLock();
    }
  }

  async function showPreview(entry) {
    preview?.abort();
    const controller = new AbortController();
    preview = controller;
    const kind = kindOf(entry);
    byId("upload-preview-title").textContent = entry.name;
    previewContent.replaceChildren(element("p", "upload-meta", metadata(entry).join(" · ")));
    previewActions.replaceChildren(downloadLink(entry));
    dialog.showModal();

    if (kind === "image") {
      const image = element("img", "upload-preview-image");
      image.alt = entry.name;
      image.addEventListener("error", () =>
        image.replaceWith(element("p", "", "This image could not be displayed.")), { once: true });
      image.src = entry.url.href;
      previewContent.append(image);
    } else if (kind === "pdf" && entry.mime === "application/pdf") {
      const open = element("a", "upload-action", "Open PDF");
      open.href = entry.url.href;
      open.target = "_blank";
      open.rel = "noopener noreferrer";
      previewActions.prepend(open);
    } else if (kind === "text" || kind === "json") {
      const output = element("pre", "upload-preview-text", "Loading preview…");
      output.tabIndex = 0;
      previewContent.append(output);
      try {
        const response = await fetchResource(entry.url, controller.signal);
        if (!response.ok) throw new Error("Webserv returned HTTP " + response.status + ".");
        const { text, truncated } = await readPreview(response);
        if (controller.signal.aborted) return;
        let displayed = text;
        if (kind === "json" && !truncated) {
          try {
            displayed = JSON.stringify(JSON.parse(text), null, 2);
          } catch {
            // Invalid JSON is still readable as plain text.
          }
        }
        output.textContent = displayed || "Empty file";
        if (truncated) previewContent.append(element("p", "upload-meta", "Preview limited to the first 256 KiB."));
      } catch (error) {
        if (!controller.signal.aborted) output.textContent = "Preview unavailable. " + error.message;
      }
    } else {
      previewContent.append(element("p", "", "Download the original file to open it."));
    }
  }

  function mount(hash) {
    const target = hash === "#requests" ? byId("request-files") : hash === "#uploads" ? byId("uploads") : null;
    if (!target) return;
    if (explorer.parentElement !== target) target.append(explorer);
    if (!listing) loadDirectory();
  }

  byId("upload-refresh").addEventListener("click", () => loadDirectory());
  byId("upload-parent").addEventListener("click", () => loadDirectory(new URL("..", directory)));
  viewToggle.addEventListener("click", () => {
    gallery = !gallery;
    viewToggle.setAttribute("aria-pressed", String(gallery));
    renderEntries();
  });
  dialog.addEventListener("keydown", event => {
    if (event.key !== "Escape") return;
    event.preventDefault();
    dialog.close();
  });
  dialog.addEventListener("close", () => {
    if (!dialog.open) preview?.abort();
  });
  document.addEventListener("webserv:tab-change", ({ detail }) => mount(detail));
  document.addEventListener("webserv:request-complete", ({ detail }) => {
    const url = new URL(detail.url, location.origin);
    const upload = detail.method === "POST" && detail.status === 201 && within(url, uploadRoute);
    const deletion = detail.method === "DELETE" && detail.status === 204 && within(url, root);
    if (upload || deletion) loadDirectory();
  });
  mount(document.querySelector('[role="tab"][aria-selected="true"]').hash);
})();
