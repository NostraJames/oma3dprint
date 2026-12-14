#pragma once

#include <QHash>
#include <QImage>
#include <QJsonObject>
#include <QObject>
#include <deque>

// Watches a print for signs that it has gone wrong and says so: "watch" for
// something that may pass, "alert" for something to act on. Every check is
// local: the printer's own reports, and a few numbers from its camera pictures.
//
// Reasons: "failed" (the printer gave up), "error" (it reports an error code),
// "stalled" (no progress for a long time), "cold" (the nozzle lost its heat),
// "hms" (it reports a warning), "plate" (while the printer is still preparing,
// the camera sees something left on the plate), "scene" (the picture changed far more than a
// growing print explains, which is what spaghetti or a knocked-off part does),
// and "test".
//
// Nothing but "failed" and "plate" is judged while the printer is preparing
// (heating, levelling, before the first layer): that is when it is meant to
// be heating up and moving about.
//
// Time is passed in, in milliseconds, so tests can run it as fast as they like.
class Watchdog : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString level READ level NOTIFY changed)   // "ok", "watch" or "alert"
    Q_PROPERTY(QString reason READ reason NOTIFY changed)
    Q_PROPERTY(int detail READ detail NOTIFY changed)     // minutes, an error code, a percent...
    Q_PROPERTY(double sceneChange READ sceneChange NOTIFY sceneChanged)

public:
    struct Limits {
        qint64 stallWatch = 15 * 60 * 1000;
        qint64 stallAlert = 30 * 60 * 1000;
        qint64 cold = 60 * 1000;
        qint64 sample = 20 * 1000;        // how often a picture is kept
        qint64 sceneWindow = 5 * 60 * 1000; // a picture is compared with one this old
        qint64 cooldown = 10 * 60 * 1000; // after a dismissal the same reason stays quiet this long
        double sceneWatch = 0.20;         // share of the picture that changed
        double sceneAlert = 0.35;
        double plateAlert = 0.12;         // share of the plate picture unlike the empty plate
        int plateStreak = 3;
        int sceneStreak = 3;              // in a row, so a passing hand or shadow doesn't count
    };

    explicit Watchdog(QObject *parent = nullptr) : QObject(parent) {}
    explicit Watchdog(const Limits &limits, QObject *parent = nullptr) : QObject(parent), m_limits(limits) {}

    QString level() const;
    QString reason() const;
    int detail() const;
    double sceneChange() const { return m_scene; }

    // The printer's merged state, after each report; and the clock alone.
    void onStatus(const QJsonObject &print, qint64 now);
    void tick(qint64 now) { evaluate(now); }
    void onFrame(const QImage &image, qint64 now);
    // Dismisses the alert; the same reason stays quiet for a while.
    void dismiss(qint64 now);
    // Raises an alert by hand, to see what one looks like.
    void raise(const QString &reason, int detail = 0);
    void reset();

    // The picture of the empty plate that leftovers are judged against: the
    // first layer's, kept from the last print, since the plate was clear then.
    QImage plateReference() const { return m_plateRef; }
    void setPlateReference(const QImage &gray) { m_plateRef = gray; }
    // The printer is getting ready: PREPARE, or RUNNING before layer 1.
    bool preparing() const;

signals:
    void changed();
    void sceneChanged();
    // A new alert, once.
    void alerted(const QString &reason, int detail);
    // A new picture of the empty plate, to keep.
    void plateLearned(const QImage &gray);

private:
    struct Sample {
        qint64 at;
        QImage gray;
        double mean;
    };
    void evaluate(qint64 now);
    void latch(const QString &reason, int detail, qint64 now);
    void setWatch(const QString &reason, int detail);
    static QImage sampleOf(const QImage &image, double &mean);
    // Share of pixels that differ from the other picture once a change of
    // light is allowed for; `shift` is that change of light.
    static double difference(const QImage &a, const QImage &b, int &shift);
    static double number(const QJsonObject &o, const char *key);

    Limits m_limits;
    QString m_state, m_prevState;
    QJsonObject m_print;

    QString m_alertReason, m_watchReason;
    int m_alertDetail = 0, m_watchDetail = 0;
    QHash<QString, qint64> m_quietUntil;

    int m_lastError = 0;
    qint64 m_progressKey = -1, m_progressAt = 0;
    qint64 m_coldSince = -1;

    QImage m_plateRef;
    bool m_plateLearned = false;
    qint64 m_plateAt = -1;
    int m_plateStreak = 0;
    bool m_plateFound = false;

    std::deque<Sample> m_samples;
    double m_scene = 0;
    int m_streak = 0, m_sceneLevel = 0; // 0 fine, 1 watch, 2 alert
};
