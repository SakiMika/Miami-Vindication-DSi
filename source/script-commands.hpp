#pragma once

#include <string>
#include <vector>

struct ScriptCommand {
    struct Argument {
        const char* label;
        std::string value;
    };

    static constexpr unsigned kNoText = 0xffffffff;
    unsigned offset, opcode;
    const char* name;
    unsigned textKey = kNoText;
    std::vector<Argument> arguments;
};

// Decode only from known instruction addresses. An unknown layout ends that run.
std::vector<ScriptCommand> decodeScriptCommands(const std::vector<unsigned char>& bytes, unsigned origin,
                                                const std::vector<unsigned>& starts);
