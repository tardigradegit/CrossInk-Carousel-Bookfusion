"""Use the pinned EPDiy driver's synchronous shutdown path on the Plus."""
from pathlib import Path

Import("env")


def plus_panel(build_env, node):
    source = Path(node.srcnode().get_abspath())
    text = source.read_text(encoding="utf8")
    # Without a timer the driver's normal fallback shuts down the panel under
    # its existing mutex before releasing the render task, including on error.
    create = "if (g_powerLock) esp_timer_create(&timerArgs, &g_powerOffTimer);"
    fallback = "if (!g_powerOffTimer || esp_timer_start_once(g_powerOffTimer, kPowerHoldUs) != ESP_OK) powerOffLocked();"
    if text.count(create) != 1 or fallback not in text:
        raise RuntimeError("Review Plus panel power handling after SDK change")
    output = Path(build_env.subst("$BUILD_DIR")) / "PlusEpdiyDriver.cpp"
    output.parent.mkdir(parents=True, exist_ok=True)
    patched = text.replace(create, "(void)timerArgs;")
    # Keep DU for small keyboard/list edits. Use the SDK's standard full
    # waveform for larger transitions, including staged grayscale overlays.
    entry = "bool drawFront(Draw how, const bool grayApprox = false) {"
    if patched.count(entry) != 1:
        raise RuntimeError("Review Plus refresh modes after SDK change")
    patched = patched.replace(entry, entry + "\n  if (how == Draw::Gc16Reinforced) how = Draw::Gc16All;")
    if not output.exists() or output.read_text(encoding="utf8") != patched:
        output.write_text(patched, encoding="utf8")
    print("Metalio Plus: synchronous panel shutdown")
    local = build_env.Clone()
    local.Prepend(CPPPATH=[str(source.parent)])
    return local.Object(str(output))


env.AddBuildMiddleware(plus_panel, "*driver/EpdiyDriver.cpp")
