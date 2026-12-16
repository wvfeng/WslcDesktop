#include <sunfleck/ui.hpp>
#include <iostream>

int main()
{
    sunfleck::App app(UI_SOFTWARE, true);
    auto block = app.createNode(UI_TEXT_BLOCK);
    app.setRoot(block);
    app.openWindow();
    for (int length : {4096, 4097, 65536, 262144, 1048576})
    {
        std::string text(length - 1, 'x');
        for (size_t i = 79; i < text.size(); i += 80)
            text[i] = '\n';
        text += "\xe4\xb8\xad";
        block.setText(text.c_str());
        app.poll(0);
        if (text != block.text())
            return 1;
        std::cout << length << " UTF-16 units OK\n";
    }
}
