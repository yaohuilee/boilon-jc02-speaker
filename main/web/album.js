"use strict";

const side = 180;
const frameBytes = side * side * 2;
const originalLimit = 2 * 1024 * 1024;
const frameLimit = 60;
const sourcePixelLimit = 2_097_152;
const mimeTypes = ["image/jpeg", "image/png", "image/gif"];
const form = document.querySelector("#upload");
const input = document.querySelector("#image");
const preview = document.querySelector("#preview");
const submit = form.querySelector("[type=submit]");
const selection = document.querySelector("#selection");
const filename = document.querySelector("#filename");
const dropZone = document.querySelector(".drop-zone");
const lightbox = document.querySelector("#photo-dialog");
const clearButton = document.querySelector("#clear");
const quota = document.querySelector("#photo-quota");
const standbyNote = document.querySelector("#standby-status");
const notice = document.querySelector("#notice");
const photos = document.querySelector("#photos");
let selectedFile, previewUrl;
let uploading = false, changingPhoto = false;
let listRevision = 0;

function canvas(width, height) {
    const element = document.createElement("canvas");
    element.width = width;
    element.height = height;
    return element.getContext("2d", {willReadFrequently: true});
}

function writeFrame(out, index, context, image, width, height, delay) {
    const scale = side / Math.max(width, height);
    const w = Math.max(1, Math.round(width * scale));
    const h = Math.max(1, Math.round(height * scale));
    context.fillStyle = "#000";
    context.fillRect(0, 0, side, side);
    context.drawImage(image, Math.floor((side - w) / 2), Math.floor((side - h) / 2), w, h);
    const {data} = context.getImageData(0, 0, side, side);
    const offset = index * (frameBytes + 2);
    out[offset] = delay & 255;
    out[offset + 1] = delay >> 8;
    for (let src = 0, dst = offset + 2; src < data.length; src += 4, dst += 2) {
        const pixel = ((data[src] & 248) << 8) | ((data[src + 1] & 252) << 3) | (data[src + 2] >> 3);
        out[dst] = pixel & 255;
        out[dst + 1] = pixel >> 8;
    }
}

function gifFrames(raw, target) {
    const gif = GIFuct.parseGIF(raw);
    const {width, height, backgroundColorIndex} = gif.lsd;
    const frames = gif.frames.filter(frame => frame.image);
    if (!width || !height || width * height > sourcePixelLimit || !frames.length || frames.length > frameLimit) {
        throw new Error("GIF 尺寸过大或帧数超过 60。");
    }
    let totalPixels = 0;
    for (const {image} of frames) {
        const {width: w, height: h, left, top} = image.descriptor;
        if (!w || !h || left + w > width || top + h > height ||
            image.data.minCodeSize < 2 || image.data.minCodeSize > 8) {
            throw new Error("GIF 的帧数据无效。");
        }
        totalPixels += w * h;
    }
    if (totalPixels > 20_000_000) throw new Error("GIF 总像素过多，请先缩小图片。");

    const composition = canvas(width, height);
    const patch = canvas(1, 1);
    const background = gif.gct?.[backgroundColorIndex];
    const initiallyTransparent = frames[0].gce?.extras.transparentColorGiven;
    if (background) composition.fillStyle = `rgb(${background.join(",")})`;
    if (background && !initiallyTransparent) composition.fillRect(0, 0, width, height);
    const out = new Uint8Array(frames.length * (frameBytes + 2));
    frames.forEach((source, index) => {
        const frame = GIFuct.decompressFrame(source, gif.gct, true);
        const {left, top, width: w, height: h} = frame.dims;
        const saved = frame.disposalType === 3 ? composition.getImageData(left, top, w, h) : null;
        patch.canvas.width = w;
        patch.canvas.height = h;
        patch.putImageData(new ImageData(frame.patch, w, h), 0, 0);
        composition.drawImage(patch.canvas, left, top);
        const delay = Math.max(60, Math.min(frame.delay || 100, 10_000));
        writeFrame(out, index, target, composition.canvas, width, height, delay);
        if (frame.disposalType === 2) {
            if (background && !initiallyTransparent && frame.transparentIndex === undefined) {
                composition.fillRect(left, top, w, h);
            } else {
                composition.clearRect(left, top, w, h);
            }
        } else if (saved) {
            composition.putImageData(saved, left, top);
        }
    });
    return out;
}

function imageType(raw) {
    const bytes = new Uint8Array(raw);
    const png = [137, 80, 78, 71, 13, 10, 26, 10];
    if (bytes[0] === 255 && bytes[1] === 216 && bytes[2] === 255) return 1;
    if (png.every((byte, index) => bytes[index] === byte)) return 2;
    const signature = String.fromCharCode(...bytes.subarray(0, 6));
    if (signature === "GIF87a" || signature === "GIF89a") return 3;
    throw new Error("请选择有效的 JPEG、PNG 或 GIF。");
}

async function staticFrame(raw, type, context) {
    const url = URL.createObjectURL(new Blob([raw], {type: mimeTypes[type - 1]}));
    try {
        const image = new Image();
        image.src = url;
        await image.decode();
        const {naturalWidth: w, naturalHeight: h} = image;
        if (!w || !h || w * h > 25_000_000) throw new Error("图片像素过多，请先缩小图片。");
        const out = new Uint8Array(frameBytes + 2);
        writeFrame(out, 0, context, image, w, h, 0);
        return out;
    } finally {
        URL.revokeObjectURL(url);
    }
}

async function encode(file) {
    if (file.size > originalLimit) throw new Error("原图不能超过 2 MiB。");
    const raw = await file.arrayBuffer();
    const type = imageType(raw);
    const encoder = new TextEncoder();
    const name = file.name.replace(/[\x00-\x1f\x7f]/g, "").trim() || "照片";
    const encodedName = new Uint8Array(63);
    const nameLength = encoder.encodeInto(name, encodedName).written;
    const target = canvas(side, side);
    const frames = type === 3 ? gifFrames(raw, target) : await staticFrame(raw, type, target);
    const header = new ArrayBuffer(12);
    const fields = new DataView(header);
    fields.setUint32(0, 0x4a434131); // JCA1
    fields.setUint8(4, type);
    fields.setUint8(5, nameLength);
    fields.setUint16(6, frames.length / (frameBytes + 2), true);
    fields.setUint32(8, raw.byteLength, true);
    return new Blob([header, encodedName.subarray(0, nameLength), raw, frames], {type: "application/octet-stream"});
}

async function request(url, options) {
    const response = await fetch(url, options);
    if (response.status === 404) throw new Error("相册或登录会话已失效，请返回 Web 配置首页。");
    if (!response.ok) throw new Error(await response.text());
    return response;
}

function feedback(message, tone = "info") {
    notice.textContent = message;
    notice.className = "notice " + tone;
    notice.hidden = !message;
}

async function standbyStatus() {
    return (await request("/album/standby")).json();
}

function markStandby(status) {
    let selected;
    for (const card of photos.querySelectorAll("[data-photo-id]")) {
        const configured = status.fixed === card.dataset.photoId;
        const active = configured && status.mode === "fixed";
        card.classList.toggle("is-fixed", active);
        card.querySelector(".tag").hidden = !active;
        card.querySelector("[data-set-standby]").disabled = active;
        if (configured) selected = card.dataset.photoName;
    }
    if (status.mode === "clock") standbyNote.textContent = "当前待机显示时钟。";
    else if (status.mode === "rotate") standbyNote.textContent = "当前待机相册使用轮播。";
    else standbyNote.textContent = selected ? `当前固定待机图：${selected}`
                                             : `当前固定待机图：内置「${status.fallbackName}」`;
    standbyNote.hidden = false;
}

async function saveStandby(id) {
    const response = await request("/album/standby?id=" + id, {method: "POST"});
    const ticket = Number(await response.text());
    for (let attempt = 0; attempt < 20; ++attempt) {
        const status = await standbyStatus();
        if (status.ticket === ticket) {
            markStandby(status);
            if (!status.saved) throw new Error("保存待机图失败，请稍后重试。");
            return;
        }
        await new Promise(resolve => setTimeout(resolve, 100));
    }
    throw new Error("暂未收到保存结果，请刷新后查看。");
}

function item(id, name, revision) {
    const article = document.createElement("article");
    article.className = "photo-card";
    article.dataset.photoId = id;
    article.dataset.photoName = name;
    const open = document.createElement("button");
    open.className = "photo-preview";
    open.type = "button";
    open.disabled = true;
    open.setAttribute("aria-label", "预览 " + name);
    open.textContent = "正在加载…";
    const image = document.createElement("img");
    image.alt = name;
    const meta = document.createElement("div");
    meta.className = "photo-meta";
    const label = document.createElement("p");
    label.textContent = name;
    label.title = name;
    const badge = document.createElement("span");
    badge.className = "tag enabled";
    badge.textContent = "当前固定待机图";
    badge.hidden = true;
    const set = document.createElement("button");
    set.type = "button";
    set.className = "btn";
    set.dataset.setStandby = "";
    set.textContent = "设为待机图";
    set.setAttribute("aria-label", "设为固定待机图 " + name);
    const remove = document.createElement("button");
    remove.type = "button";
    remove.className = "btn danger";
    remove.setAttribute("aria-label", "删除 " + name);
    remove.textContent = "删除";
    const url = "/album/item?id=" + id;
    open.onclick = () => {
        if (typeof lightbox.showModal !== "function") {
            window.open(url, "_blank", "noopener");
            return;
        }
        document.querySelector("#photo-title").textContent = name;
        lightbox.querySelector("img").src = url;
        lightbox.showModal();
    };
    set.onclick = async () => {
        if (changingPhoto || uploading) return;
        changingPhoto = set.disabled = true;
        try {
            feedback("正在保存固定待机图…");
            await saveStandby(id);
            feedback("已设为固定待机图。", "success");
        } catch (error) {
            feedback(error.message, "error");
            set.disabled = false;
        } finally {
            changingPhoto = false;
        }
    };
    remove.onclick = async () => {
        if (changingPhoto || uploading) return;
        changingPhoto = remove.disabled = true;
        try {
            const current = await standbyStatus();
            const fixed = current.fixed === id;
            const warning = current.mode === "fixed" ? "删除后待机将回退到" : "以后固定显示时将使用";
            const message = `删除「${name}」？` +
                (fixed ? `${warning}内置「${current.fallbackName}」。` : "");
            if (!await confirmAction(message)) return;
            const destination = fixed ? url + "&fallback=" + current.fallback : url;
            await request(destination, {method: "POST"});
            await loadPhotos();
            feedback(fixed && current.mode === "fixed" ? `照片已删除。待机图已回退到内置「${current.fallbackName}」。`
                                                       : "照片已删除。", "success");
        } catch (error) {
            feedback(error.message, "error");
        } finally {
            changingPhoto = remove.disabled = false;
        }
    };
    const actions = document.createElement("div");
    actions.className = "actions";
    actions.append(set, remove);
    meta.append(label, badge, actions);
    article.append(open, meta);
    photos.append(article);
    return async () => {
        if (revision !== listRevision) return;
        image.src = url;
        try {
            await image.decode();
            open.replaceChildren(image);
            open.disabled = false;
        } catch {
            open.textContent = "预览加载失败";
        }
    };
}

async function loadPhotos() {
    const revision = ++listRevision;
    const response = await request("/album/list");
    const entries = (await response.text()).trimEnd().split("\n").filter(Boolean);
    const status = await standbyStatus();
    if (revision !== listRevision) return;
    photos.replaceChildren();
    quota.textContent = entries.length + " / 16 张";
    if (!entries.length) {
        emptyGallery("还没有上传的照片。");
        markStandby(status);
        return;
    }
    const thumbnails = entries.map(entry => item(entry.slice(0, 8), entry.slice(9), revision));
    markStandby(status);
    // The device accepts a limited number of connections. Load previews in order.
    for (const load of thumbnails) await load();
}

function emptyGallery(message) {
    const empty = document.createElement("p");
    empty.className = "empty";
    empty.textContent = message;
    photos.replaceChildren(empty);
}

function selectFile(file) {
    URL.revokeObjectURL(previewUrl);
    selectedFile = file;
    selection.hidden = !file;
    submit.disabled = !file || uploading;
    if (!file) {
        preview.removeAttribute("src");
        return;
    }
    filename.textContent = file.name;
    previewUrl = URL.createObjectURL(file);
    preview.src = previewUrl;
}

input.addEventListener("change", () => {
    selectFile(input.files[0]);
    feedback("");
});
clearButton.onclick = () => {
    form.reset();
    selectFile(null);
    feedback("");
    input.focus();
};
dropZone.addEventListener("dragover", event => {
    event.preventDefault();
    if (!uploading) dropZone.classList.add("is-dragging");
});
dropZone.addEventListener("dragleave", event => {
    if (!dropZone.contains(event.relatedTarget)) dropZone.classList.remove("is-dragging");
});
dropZone.addEventListener("drop", event => {
    event.preventDefault();
    dropZone.classList.remove("is-dragging");
    if (uploading) return;
    const [file, extra] = event.dataTransfer.files;
    if (!file || extra) {
        feedback("请一次拖入一张图片。", "error");
        return;
    }
    form.reset();
    selectFile(file);
    feedback("");
});
lightbox.addEventListener("close", () => lightbox.querySelector("img").removeAttribute("src"));

form.addEventListener("submit", async event => {
    event.preventDefault();
    const file = selectedFile;
    if (!file || uploading || changingPhoto) return;
    uploading = true;
    submit.disabled = input.disabled = clearButton.disabled = true;
    try {
        feedback("正在转换图片…");
        await new Promise(resolve => requestAnimationFrame(() => setTimeout(resolve, 0)));
        const body = await encode(file);
        feedback("正在写入 microSD…");
        await request("/album", {method: "POST", body});
        form.reset();
        selectFile(null);
        feedback("照片已上传。", "success");
        await loadPhotos();
    } catch (error) {
        feedback(error.message, "error");
    } finally {
        uploading = false;
        input.disabled = clearButton.disabled = false;
        submit.disabled = !selectedFile;
    }
});

loadPhotos().catch(error => emptyGallery(error.message));
