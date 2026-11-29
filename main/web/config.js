"use strict";

function confirmAction(message, title = "确认删除", accept = "删除") {
    const dialog = document.createElement("dialog");
    if (typeof dialog.showModal !== "function") return Promise.resolve(window.confirm(message));
    dialog.innerHTML = `<h2 id="confirm-title">${title}</h2><p></p>
        <form method="dialog" class="actions"><button class="btn" value="cancel" autofocus>取消</button>
        <button class="btn danger" value="delete">${accept}</button></form>`;
    dialog.setAttribute("aria-labelledby", "confirm-title");
    dialog.querySelector("p").textContent = message;
    document.body.append(dialog);
    return new Promise(resolve => {
        dialog.addEventListener("close", () => {
            const accepted = dialog.returnValue === "delete";
            dialog.remove();
            resolve(accepted);
        }, {once: true});
        dialog.showModal();
    });
}

const links = document.querySelectorAll("[data-section]");
function markSection() {
    const active = location.hash === "#prompts" ? "prompts" : "alarms";
    for (const link of links) {
        if (location.pathname === "/" && document.getElementById(active) && link.dataset.section === active) {
            link.setAttribute("aria-current", "location");
        } else {
            link.removeAttribute("aria-current");
        }
    }
}
markSection();
window.addEventListener("hashchange", markSection);

function enableProbe(button, field, result, route, parameter) {
    button.disabled = false;
    button.addEventListener("click", async () => {
        if (!field.reportValidity()) return;
        const source = field.value;
        button.disabled = true;
        result.hidden = false;
        result.className = "notice info";
        result.textContent = "正在通过音箱测试地址…";
        try {
            const response = await fetch(route, {
                method: "POST",
                headers: {"Content-Type": "application/x-www-form-urlencoded"},
                body: new URLSearchParams({action: "probe", [parameter]: source}),
            });
            const text = await response.text();
            result.className = response.ok ? "notice success" : "notice error";
            result.textContent = response.status === 404 ? "会话已结束，请重新登录。" : text;
        } catch {
            result.className = "notice error";
            result.textContent = "无法连接音箱，请检查 Web 配置是否仍开启。";
        } finally {
            button.disabled = false;
            if (field.value !== source) result.hidden = true;
        }
    });
    field.addEventListener("input", () => { result.hidden = true; });
}

for (const button of document.querySelectorAll("[data-time-probe]")) {
    const key = button.dataset.timeProbe;
    enableProbe(button, button.form.elements.namedItem(key),
                button.form.querySelector(`[data-time-status="${key}"]`), "/time", "server");
}

for (const field of document.querySelectorAll("[data-max-bytes]")) {
    field.addEventListener("input", () => field.setCustomValidity(""));
}
for (const form of document.querySelectorAll("[data-rule], [data-bytes]")) {
    let permittedDelete = false;
    const date = form.elements.namedItem("date");
    const interval = form.elements.namedItem("interval");
    const message = form.querySelector("[data-form-error]");
    form.addEventListener("input", () => { if (message) message.hidden = true; });
    form.addEventListener("submit", async event => {
        const action = event.submitter?.value;
        if (action === "up" || action === "down") return;
        if (action === "delete" || action === "restore") {
            if (permittedDelete) return;
            event.preventDefault();
            const accepted = action === "restore"
                ? await confirmAction("恢复默认会替换现有列表。继续吗？", "恢复默认电台", "恢复默认")
                : await confirmAction(form.hasAttribute("data-station") ? "删除这台电台？" : "删除这条提醒？");
            if (accepted) {
                permittedDelete = true;
                form.requestSubmit(event.submitter);
                permittedDelete = false;
            }
            return;
        }
        for (const field of form.querySelectorAll("[data-max-bytes]")) {
            const limit = Number(field.dataset.maxBytes);
            if (new TextEncoder().encode(field.value).length > limit) {
                event.preventDefault();
                field.setCustomValidity(`最多 ${limit} 个 UTF-8 字节，请缩短内容。`);
                field.reportValidity();
                break;
            }
        }
        if (event.defaultPrevented || !message) return;
        if (!date?.value && !form.querySelector("fieldset input:checked")) {
            message.textContent = "请至少选择一个星期。";
        } else if (interval && Number(interval.value) > 0 && form.elements.end.value === form.elements.time.value) {
            message.textContent = "循环播报的开始和结束时间需要不同。";
        } else {
            return;
        }
        event.preventDefault();
        message.hidden = false;
    });

    for (const button of form.querySelectorAll("button[value=delete], button[value=restore]")) {
        button.disabled = false;
    }
    const probe = form.querySelector("[data-probe]");
    if (probe) {
        enableProbe(probe, form.elements.namedItem("url"),
                    form.querySelector("[data-probe-status]"), "/radio", "url");
    }

    if (date) {
        const weekdays = form.querySelector("fieldset");
        const update = () => { weekdays.hidden = !!date.value; };
        date.addEventListener("input", update);
        update();
    }

    if (interval) {
        const end = form.elements.namedItem("end");
        const update = () => { end.disabled = !(Number(interval.value) > 0); end.required = !end.disabled; };
        interval.addEventListener("input", update);
        update();
    }
}
