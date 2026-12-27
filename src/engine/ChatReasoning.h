#pragma once
#include <QJsonArray>
#include <QJsonObject>
#include <QStringList>

// Per-request controls advertised by the running service, never inferred from a model name.
namespace ChatReasoning {
inline QString endpoint(const QString &engine) {
    if (engine == "splash") return "/v1/models";
    if (engine == "llama") return "/props";
    return {};
}

inline QStringList options(const QString &engine, const QString &model, const QJsonObject &metadata) {
    QJsonArray levels, rejected;
    bool toggle = false;
    if (engine == "splash") {
        for (const auto &entry : metadata["data"].toArray()) {
            const auto item = entry.toObject();
            if (item["id"].toString() != model) continue;
            const auto reasoning = item["reasoning"].toObject();
            // Null means the model decides or the server has locked the effort.
            if (!reasoning["thinks"].isBool()) return {};
            levels = reasoning["efforts"].toArray();
            toggle = true;
            break;
        }
    } else if (engine == "llama") {
        const auto caps = metadata["chat_template_caps"].toObject();
        levels = caps["reasoning_effort_levels"].toArray();
        rejected = caps["reasoning_effort_rejected"].toArray();
        toggle = metadata["chat_template"].toString().contains("enable_thinking");
    }
    QStringList choices;
    if (toggle || (levels.contains("none") && !rejected.contains("none"))) choices << "none";
    for (const auto &level : levels) {
        static const QStringList known{"minimal","low","medium","high","xhigh","max"};
        const auto value = level.toString();
        if (known.contains(value) && !rejected.contains(level) && !choices.contains(value))
            choices << value;
    }
    if (toggle && choices.size() == 1 && levels.isEmpty()) choices << "on";
    if (!choices.isEmpty()) choices.prepend("auto");
    return choices;
}

inline void apply(QJsonObject &body, const QString &engine, const QString &choice) {
    if (choice == "auto") return;
    if (choice == "on" || (engine == "llama" && choice == "none")) {
        body["chat_template_kwargs"] = QJsonObject{{"enable_thinking", choice == "on"}};
        if (choice == "on") return;
    }
    body["reasoning_effort"] = choice;
}
}
