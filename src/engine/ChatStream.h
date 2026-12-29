#pragma once
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

// OpenAI-compatible single-choice SSE. A later usage event or [DONE] must
// never turn an error or a token limit into a successful answer.
struct ChatStream {
    QString reason, error;
    bool sawChoice = false;
    bool complete() const { return sawChoice && reason == "stop" && error.isEmpty(); }
    bool failed() const { return !reason.isEmpty() && reason != "stop"; }

    QJsonObject read(const QByteArray &line) {
        if (!line.startsWith("data:") || reason == "error") return {};
        const auto data = line.mid(5).trimmed();
        if (data.isEmpty()) return {};
        if (data == "[DONE]") {
            if (reason.isEmpty() && sawChoice) reason = "stop";
            return {};
        }
        const auto doc = QJsonDocument::fromJson(data);
        const auto event = doc.object();
        const auto problem = event.value("error");
        if (!doc.isObject() || (!problem.isUndefined() && !problem.isNull())) {
            reason = "error";
            error = problem.toObject().value("message").toString(problem.toString());
            if (error.isEmpty()) error = event.value("message").toString("Invalid chat stream");
            return {};
        }
        const auto choices = event.value("choices").toArray();
        if (!choices.isEmpty()) {
            const auto first = choices.first().toObject();
            const auto finish = first.value("finish_reason").toString();
            if (first.contains("delta") || !finish.isEmpty()) sawChoice = true;
            if (!finish.isEmpty() && !failed()) reason = finish;
        }
        return event;
    }
};
