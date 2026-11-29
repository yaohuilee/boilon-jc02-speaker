"use strict";

const uploadForm = document.querySelector("[data-music-upload]");
const picker = uploadForm.querySelector("input[type=file]");
const uploadButton = uploadForm.querySelector("button");
const progress = uploadForm.querySelector("progress");
const notice = document.querySelector("[data-music-notice]");
const entries = document.querySelector("[data-music-files]");
const empty = document.querySelector("[data-music-empty]");
const refresh = document.querySelector("[data-music-refresh]");

function showNotice(message, style) {
    notice.className = `notice ${style}`;
    notice.textContent = message;
    notice.hidden = false;
}

function encodeName(name) {
    const bytes = new TextEncoder().encode(name);
    if (bytes.length > 127 || !/\.mp3$/i.test(name) || /^[. ]| \.mp3$/i.test(name) || /[\x00-\x1f\x7f/\\:*?"<>|]/.test(name)) {
        throw new Error("请输入有效的 MP3 文件名，最多 127 个 UTF-8 字节。");
    }
    return Array.from(bytes, byte => byte.toString(16).padStart(2, "0")).join("");
}

function waitForUpload(file, name) {
    return new Promise((resolve, reject) => {
        const request = new XMLHttpRequest();
        request.open("POST", "/music/files");
        request.setRequestHeader("Content-Type", "application/octet-stream");
        request.setRequestHeader("X-Music-Name", name);
        request.upload.onprogress = event => {
            if (event.lengthComputable) progress.value = 100 * event.loaded / event.total;
        };
        request.onload = () => {
            if (request.status === 200) resolve();
            else reject(new Error(request.status === 404 ? "会话已结束，请重新登录。" : request.responseText));
        };
        request.onerror = () => reject(new Error("连接中断，请刷新列表后重试。"));
        request.send(file);
    });
}

function busy(on) {
    picker.disabled = uploadButton.disabled = refresh.disabled = on;
    for (const field of entries.querySelectorAll("button, input")) field.disabled = on;
}

function makeRow(file) {
    const row = document.createElement("article");
    row.className = "music-row";
    row.innerHTML = `<div><strong></strong><p class="muted"></p></div>
        <div class="actions"><button type="button" class="btn">重命名</button>
        <button type="button" class="btn danger">删除</button></div>
        <form class="stack music-rename" hidden><label class="field">文件名<input required></label>
        <div class="actions"><button type="submit" class="btn primary">保存</button>
        <button type="button" class="btn">取消</button></div></form>`;
    row.querySelector("strong").textContent = file.name;
    const size = file.bytes >= 1048576 ? `${(file.bytes / 1048576).toFixed(1)} MiB` : `${Math.ceil(file.bytes / 1024)} KiB`;
    row.querySelector("p").textContent = `${file.folder || "microSD 根目录"} · ${size}`;
    const [rename, remove, , cancel] = row.querySelectorAll("button");
    const editor = row.querySelector("form");
    const field = editor.querySelector("input");
    rename.addEventListener("click", () => {
        field.value = file.name;
        field.setCustomValidity("");
        editor.hidden = false;
        field.focus();
        field.setSelectionRange(0, Math.max(0, file.name.length - 4));
    });
    cancel.addEventListener("click", () => { editor.hidden = true; rename.focus(); });
    field.addEventListener("input", () => field.setCustomValidity(""));
    editor.addEventListener("submit", event => {
        event.preventDefault();
        const input = field.value.trim();
        let encoded;
        try {
            encoded = encodeName(/\.mp3$/i.test(input) ? input : `${input}.mp3`);
        } catch (error) {
            field.setCustomValidity(error.message);
            field.reportValidity();
            return;
        }
        editFile(file, "rename", encoded);
    });
    remove.addEventListener("click", async () => {
        if (await confirmAction(`从 microSD 删除「${file.name}」？`)) await editFile(file, "delete");
    });
    return row;
}

async function responseText(response) {
    if (response.status === 404) throw new Error("会话已结束，请重新登录。");
    return response.text();
}

async function loadFiles() {
    const response = await fetch("/music/files");
    if (!response.ok) {
        entries.replaceChildren();
        empty.hidden = true;
        throw new Error(await responseText(response));
    }
    const files = await response.json();
    entries.replaceChildren(...files.map(makeRow));
    empty.textContent = "没有找到 MP3 曲目。";
    empty.hidden = files.length > 0;
}

async function editFile(file, action, encoded) {
    busy(true);
    try {
        const headers = {"X-Music-Id": file.id, "X-Music-Action": action};
        if (encoded) headers["X-Music-Name"] = encoded;
        const response = await fetch("/music/edit", {method: "POST", headers});
        const message = await responseText(response);
        if (!response.ok) throw new Error(message);
        await loadFiles();
        showNotice(message, "success");
    } catch (error) {
        showNotice(error.message, "error");
    } finally {
        busy(false);
    }
}

async function refreshFiles() {
    busy(true);
    notice.hidden = true;
    try {
        await loadFiles();
    } catch (error) {
        empty.hidden = true;
        showNotice(error.message, "error");
    } finally {
        busy(false);
    }
}

uploadForm.addEventListener("submit", async event => {
    event.preventDefault();
    const files = Array.from(picker.files);
    const failures = [];
    let uploaded = 0;
    busy(true);
    progress.hidden = false;
    try {
        for (let i = 0; i < files.length; i++) {
            const file = files[i];
            progress.value = 0;
            showNotice(`正在上传 ${i + 1}/${files.length} · ${file.name}`, "info");
            try {
                if (!file.size || file.size > 16 * 1024 * 1024) throw new Error("文件须大于 0 字节且不超过 16 MiB。");
                await waitForUpload(file, encodeName(file.name));
                uploaded++;
            } catch (error) {
                failures.push(`${file.name} · ${error.message}`);
            }
        }
        await loadFiles();
        showNotice([`已上传 ${uploaded} 首。`, ...failures].join("\n"), failures.length ? "error" : "success");
        uploadForm.reset();
    } catch (error) {
        showNotice(error.message, "error");
    } finally {
        progress.hidden = true;
        busy(false);
    }
});

refresh.addEventListener("click", refreshFiles);
refreshFiles();
