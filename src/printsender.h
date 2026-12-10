#pragma once

#include <QEventLoopLocker>
#include <QJsonObject>
#include <QObject>
#include <QProcess>
#include <QTimer>
#include <memory>

#include "mqttclient.h"

// The printer to send to.
struct Printer {
    QString host, serial, accessCode;
    bool isValid() const { return !host.isEmpty() && !serial.isEmpty() && !accessCode.isEmpty(); }
};

// Sends a sliced .gcode.3mf to a Bambu Lab printer over the home network:
// puts the file on its card over FTPS with curl, then tells it over MQTT to
// print plate 1 of it, as Bambu Studio does in LAN mode.
class PrintSender : public QObject {
    Q_OBJECT

public:
    struct Options {
        // OrcaSlicer's plate name, which the printer calls bed_type.
        QString plateType = "Textured PEI Plate";
        // -1 for the spool on the side, 0 to 3 for an AMS lite slot.
        int slot = -1;
        // For a print of more than one colour: the AMS lite slot (0 to 3)
        // for each filament, in order. Takes the place of `slot`.
        QList<int> amsSlots;
        bool levelBed = true;
        bool timelapse = false;
    };

    explicit PrintSender(QObject *parent = nullptr);
    ~PrintSender() override;

    void send(const Printer &printer, const QString &file, const Options &options);
    void cancel();
    bool busy() const { return !m_stage.isEmpty(); }

    // The name the job gets on the card: the file's own, with anything a
    // printer or FTP might trip on replaced.
    static QString cardName(const QString &file);
    // The MQTT request that starts plate 1 of `cardName`.
    static QJsonObject printRequest(const QString &cardName, const QByteArray &md5, const Options &options);
    // The percentage in curl's --progress-bar output, or -1.
    static int uploadPercent(const QByteArray &progress);
    static QString bedType(const QString &plateType);

signals:
    // "uploading", then "starting".
    void stageChanged(const QString &stage);
    void progress(int percent);
    void sent();
    // "missingTool", "unreadable", "uploadFailed" (detail: curl's message),
    // "refused" (the access code), "unreachable", "rejected" (the printer said
    // no), "failed" (it started, then failed; detail: its error code),
    // "notStarted" (it took the command but never started the job), or
    // "noAnswer".
    void failed(const QString &kind, const QString &detail);

public:
    // What the printer's reports so far say about a job sent as `subtask`.
    // The printer acknowledges the command before deciding to run it: in
    // cloud mode on 2025+ firmware it says "success" and then drops the job,
    // so only the job itself showing up as PREPARE or RUNNING counts.
    enum class Answer { Waiting, Acknowledged, Started, Rejected, Failed };
    static Answer readAnswer(const QJsonObject &print, const QJsonObject &status, const QString &subtask);

private:
    void setStage(const QString &stage);
    void startPrint();
    void fail(const QString &kind, const QString &detail = {});

    Printer m_printer;
    Options m_options;
    QString m_file, m_cardName;
    QByteArray m_md5;
    QString m_stage;
    QProcess *m_curl = nullptr;
    QByteArray m_curlErrors;
    MqttClient m_mqtt;
    QTimer m_timeout;
    // The printer's status since it acknowledged the command, merged from its
    // partial reports, and whether it has acknowledged it.
    QJsonObject m_status;
    bool m_acknowledged = false;
    bool m_failedSeen = false;
    bool m_staleFailed = false;
    std::unique_ptr<QEventLoopLocker> m_keepAlive;
};
