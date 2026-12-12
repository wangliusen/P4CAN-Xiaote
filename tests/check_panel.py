"""Test the embedded page in Chromium with a simulated, local-only device API."""

import os
from pathlib import Path
from urllib.parse import parse_qsl, urlsplit
import sys

from playwright.sync_api import expect, sync_playwright

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
from embed_panel import render


def check(browser):
    page = browser.new_page(viewport={"width": 360, "height": 740})
    page.set_default_timeout(6000)
    errors = []
    page.on("pageerror", lambda exc: errors.append(str(exc)))
    device = dict(id=0, name="XiaoteScreen_Demo", address="DEMO", rssi=-54)
    state = dict(ok=True, version=7, token=123, bound=False, bluetooth=True,
                 generation=0, devices=[], resultsValid=False, selfTestAllowed=False,
                 autoBrightness=1, manualBrightness=75, brightness=75, phase=0,
                 timezone=8, pending=0, commandError=0, scanning=False)
    posts = []

    def reply(route):
        request = route.request
        path = urlsplit(request.url).path
        if path == "/xiaote":
            route.fulfill(body=render(), content_type="text/html; charset=utf-8")
        elif path == "/api/xiaote":
            route.fulfill(json=state)
        elif path.startswith("/api/xiaote/") and request.method == "POST":
            command = path.split("/")[-1]
            args = dict(parse_qsl(request.post_data))
            posts.append((command, args))
            if command == "scan":
                state.update(generation=state["generation"] + 1, resultsValid=True, devices=[device])
            elif command == "bind":
                state.update(bound=True, phase=6, name=device["name"], address=device["address"])
            elif command == "selftest":
                state.update(selfTest=True)
            elif command == "brightness":
                state.update(autoBrightness=int(args["auto"]), manualBrightness=int(args["brightness"]))
            elif command == "timezone":
                state.update(timezone=int(args["timezone"]))
            elif command == "unbind":
                state.update(bound=False, phase=0)
            route.fulfill(status=202, json=dict(ok=True, pending=True))
        else:
            route.abort()

    def poll(**changes):
        state.update(**changes)
        page.evaluate("document.dispatchEvent(new Event('visibilitychange'))")

    def field(name):
        return page.locator("#xt" + name)

    page.route("**/*", reply)
    page.goto("http://display.test/xiaote")
    expect(field("Scan")).to_be_enabled()
    expect(field("SelfTestBox")).to_be_hidden()
    expect(field("Zone").locator("option")).to_have_count(25)
    assert page.evaluate("document.documentElement.scrollWidth <= innerWidth")
    field("Scan").click()
    radio = field("List").get_by_role("radio")
    radio.check()
    expect(field("Bind")).to_be_enabled()
    poll(resultsValid=False)
    expect(field("Bind")).to_be_disabled()
    expect(radio).to_be_disabled()
    field("Scan").click()
    expect(radio).to_be_enabled()
    expect(radio).not_to_be_checked()
    radio.check()
    field("Bind").click()
    expect(field("Bound")).to_contain_text(device["name"])
    expect(field("SelfTest")).to_be_disabled()
    field("Test").click()
    expect(field("Message")).to_contain_text("连接测试")
    poll(selfTestAllowed=True)
    expect(field("SelfTest")).to_be_enabled()
    field("SelfTest").click()
    expect(field("Status")).to_contain_text("自检中")
    expect(field("Unbind")).to_be_disabled()
    poll(selfTest=False)
    expect(field("Message")).to_contain_text("自检已结束")
    field("AutoBrightness").uncheck()
    field("Brightness").fill("35")
    field("Zone").select_option("-4")
    poll(vehicle=True)
    expect(field("Status")).to_contain_text("同步车辆状态")
    expect(field("Brightness")).to_have_value("35")
    expect(field("Zone")).to_have_value("-4")
    field("SaveBrightness").click()
    expect(field("Message")).to_contain_text("亮度设置已保存")
    field("SaveZone").click()
    expect(field("Message")).to_contain_text("时间设置已保存")
    field("Unbind").click()
    expect(field("SelfTestBox")).to_be_hidden()
    assert [name for name, _ in posts] == [
        "scan", "scan", "bind", "test", "selftest", "brightness", "timezone", "unbind"
    ]
    assert all(args.get("token") == "123" for _, args in posts)
    assert posts[2][1] == dict(token="123", generation="2", id="0")
    assert posts[5][1] == dict(token="123", auto="0", brightness="35")
    assert posts[6][1] == dict(token="123", timezone="-4")
    assert not errors, errors
    page.close()


if __name__ == "__main__":
    with sync_playwright() as playwright:
        chromium = playwright.chromium.launch(executable_path=os.environ.get("CHROMIUM_PATH"))
        try:
            check(chromium)
        finally:
            chromium.close()
    print("Mobile settings page passed: scan expiry, binding, test, self-test, edits, unbind")
