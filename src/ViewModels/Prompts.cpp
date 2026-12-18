#include "ViewModels/Desktop.h"

namespace
{
void showPromptNode(Desktop &vm, const char *id, bool visible)
{
    ui_binding_value value{};
    value.kind = UI_VALUE_ENUM;
    value.integer = visible ? UI_VISIBLE : UI_COLLAPSED;
    vm.node(id).setPropertyValue(UI_PROPERTY_VISIBILITY, value);
}

void paint(Desktop &vm, const char *id, ui_property property, uint32_t rgb)
{
    ui_binding_value color{};
    color.kind = UI_VALUE_COLOR;
    color.integer = 0xff000000u | rgb;
    vm.node(id).setPropertyValue(property, color);
}
S firstLine(S s)
{
    s = trim(s);
    s.resize(std::min(s.size(), s.find_first_of("\r\n")));
    if (s.size() > 240)
    {
        size_t n = 240;
        while ((s[n] & 0xc0) == 0x80)
            --n;
        s = s.substr(0, n) + "…";
    }
    return s;
}
} // namespace

void Desktop::statusColors()
{
    paint(*this, "notice", UI_PROPERTY_FOREGROUND,
          noticeFailed ? (darkUI ? 0xffb4b0 : 0xb10e1c) : (darkUI ? 0xf2f4f8 : 0x24292f));
    paint(*this, "statusCard", UI_PROPERTY_BACKGROUND,
          noticeFailed ? (darkUI ? 0x452428 : 0xffeeee) : (darkUI ? 0x292b2e : 0xffffff));
    paint(*this, "statusCard", UI_PROPERTY_BORDER_BRUSH,
          noticeFailed ? (darkUI ? 0xae585d : 0xefaaac) : (darkUI ? 0x3d4146 : 0xdfe3e8));
}

void Desktop::notice(S msg, bool failed)
{
    noticeFailed = failed;
    view.statusMessage.set((failed ? "⚠  " : "") + firstLine(error(msg)));
    statusColors();
}

void Desktop::problem(S msg, S brief, S context)
{
    try
    {
        wide(msg);
    }
    catch (...)
    {
        msg = t("error");
    }
    notice(msg, true);
    // Keep arbitrary stderr, configuration and file contents out of the runtime log.
    if (context.empty())
        context = view.windowTitle.get() + "   ·   ";
    cli.log.append("[ERROR]   " + context +
                   (msg.starts_with("@") && lang.contains(msg.substr(1)) ? error(msg) : t("failed")));
    prompt({t("error"), brief.empty() ? firstLine(error(msg)) : brief, t("close"), {}});
}

void Desktop::confirm(S title, S message, S accept, std::function<void()> proceed)
{
    prompt({title, message, accept, [proceed = std::move(proceed)](Choice choice, bool) {
                if (choice == Choice::Replace)
                    proceed();
            }});
}

void Desktop::prompt(Prompt item)
{
    prompts.push_back(std::move(item));
    if (prompts.size() == 1)
        presentPrompt();
}

void Desktop::presentPrompt()
{
    auto &item = prompts.front();
    bool ask = bool(item.reply);
    bool files = item.conflict;
    endResize();
    resizing.clear();
    hoverRow = 0;
    node("shell").setEnabled(false);
    // Apply visibility before moving keyboard focus into the prompt.
    view.promptVisibility.set(true);
    view.promptTitle.set(item.title);
    view.promptMessage.set(item.message);
    view.promptIcon.set(ask ? "\ue7ba" : "\ue783");
    paint(*this, "modalIcon", UI_PROPERTY_FOREGROUND,
          ask ? (darkUI ? 0xffcf70 : 0x975600) : (darkUI ? 0xffaaa8 : 0xb10e1c));
    node("modalCard").setHeight(files ? 270 : 236);
    node("modalBody")
        .setGridTracks({{UI_GRID_PIXELS, 32},
                        {UI_GRID_STAR, 1},
                        {UI_GRID_PIXELS, files ? 32. : 0.},
                        {UI_GRID_PIXELS, 36}},
                       {{UI_GRID_STAR, 1}});
    node("modalAll").setValue(0);
    view.promptApplyAllCaption.set(t("applyAll"));
    showPromptNode(*this, "modalAll", files);
    view.promptAcceptCaption.set(item.accept);
    for (auto id : {"modalRename", "modalSkip", "modalCancel"})
    {
        node(id).setValue(0);
        showPromptNode(*this, id, S(id) == "modalCancel" ? ask : files);
    }
    view.promptSkipCaption.set(t("skip"));
    view.promptRenameCaption.set(t("rename"));
    view.promptCancelCaption.set(t("cancel"));
    ui_grid_track hidden{UI_GRID_PIXELS, 0}, visible{UI_GRID_STAR, 1};
    node("modalButtons").setWidth(files ? 460 : ask ? 264 : 144);
    node("modalButtons")
        .setGridTracks({visible},
                       {visible, files ? visible : hidden, files ? visible : hidden, ask ? visible : hidden});
    ui_node_focus(node(files ? "modalSkip" : ask ? "modalCancel" : "modalAccept").nativeHandle());
}

void Desktop::answer(Choice choice)
{
    if (!modal())
        return;
    auto item = std::move(prompts.front());
    prompts.pop_front();
    bool all = item.conflict && node("modalAll").value();
    if (modal())
        presentPrompt();
    else
    {
        view.promptVisibility.set(false);
        node("shell").setEnabled(true);
    }
    if (item.reply)
        item.reply(choice, all);
}
