"use strict";

function confirmAction(message) {
    const dialog = document.createElement("dialog");
    if (typeof dialog.showModal !== "function") return Promise.resolve(window.confirm(message));
    dialog.innerHTML = `<h2 id="confirm-title">确认删除</h2><p></p>
        <form method="dialog" class="actions"><button class="btn" value="cancel" autofocus>取消</button>
        <button class="btn danger" value="delete">删除</button></form>`;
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
        if (event.submitter?.value === "delete") {
            if (permittedDelete) return;
            event.preventDefault();
            if (await confirmAction("删除这条提醒？")) {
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

    const deleteButton = form.querySelector("button[value=delete]");
    if (deleteButton) deleteButton.disabled = false;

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
