#pragma once
#ifndef ENABLE_SIMULATION_BUTTON
#define ENABLE_SIMULATION_BUTTON 1
#endif
#include "bmsprotocol.h"
#include "canadapter.h"
#include "telemetry.h"
#include "csvwriter.h"
#include <QHash>
#include <QMainWindow>
#include <QElapsedTimer>
#include <QVector>

class QComboBox;
class QLabel;
class QPushButton;
class QStackedWidget;
class QTableWidget;
class QTimer;
class QSpinBox;
class QDoubleSpinBox;
class QCheckBox;
class QLineEdit;
class QPlainTextEdit;
class QScrollArea;
class GraphWidget;

class DashboardWindow : public QMainWindow {
public:
    explicit DashboardWindow(QWidget *parent = nullptr);
    ~DashboardWindow() override;
private:
    QWidget *createOverview();
    QWidget *createCells();
    QWidget *createTemperatures();
    QWidget *createFaults();
    QWidget *createWaveforms();
    QWidget *createMonitor();
    QWidget *createRecording();
    QWidget *createCommands();
    QWidget *createSettings();
    QWidget *page(QWidget *content);
    QWidget *panel(const QString &name, QWidget *content);
    QTableWidget *table(const QStringList &headers);
    void setupUi();
    void switchPage(int index);
    void toggleCan();
    void startDemo();
    void stopDemo();
    void demoTick();
    void consumeFrames(const QVector<CanFrame> &frames);
    void refreshUi();
    void addFrame(const CanFrame &frame, const QString &direction);
    void resetSession();
    void expireData(qint64 now);
    void trackFaults(qint64 now, const QString &stamp);
    void stopRecording();
    void refreshRecording();
    CsvWriter writer_;
    QString recordingPath_;
    qint64 recordingStart_=0, recordingDuration_=0;
    Telemetry telemetry_;
    std::array<FaultHistory,faultCount> history_{};
    QHash<quint32,qint64> previous_;
    QLabel *faultSummary_=nullptr, *balance_=nullptr;
    QTableWidget *events_=nullptr;
    bool faultStale_=false;
    void appendSample(bool force=false);
    void updateGraphs();
    void exportTable(QTableWidget *source, const QString &name);
    void exportFrames();
    void updateConnectionText();
    void updateFaults();
    void stopManualCycle();

    BmsProtocol protocol_;
    BmsState data_;
    CanAdapter *can_ = nullptr;
    QTimer *demoTimer_ = nullptr;
    QTimer *uiTimer_ = nullptr;
    QElapsedTimer clock_;
    bool demo_ = false;
    bool recording_ = false;
    bool waveformPaused_ = false;
    int demoStep_ = 0;
    quint64 receiveCount_ = 0;
    int recordedCount_ = 0;
    quint64 sequence_=0;
    int maxFrames_ = 2000;
    QVector<QStringList> captured_;
    QVector<QStringList> pendingMonitorRows_;
    QVector<QStringList> pendingRecordRows_;
    bool displayDirty_ = true;
    void flushFrameRows();
    QVector<QVector<double>> trends_;
    QVector<double> timestamps_;
    bool graphsDirty_ = true;
    bool liveDataDirty_ = false;
    qint64 lastSampleMs_ = -500;
    QVector<GraphWidget *> graphs_;
    QVector<QPushButton *> navButtons_;
    QVector<QLabel *> overviewValues_;
    QVector<QLabel *> overviewUnits_;
    QVector<QLabel *> overviewNotes_;
    QLabel *cellBarRemark_ = nullptr;
    QLabel *tempBarRemark_ = nullptr;
    QVector<QLabel *> cellValues_, cellNotes_;
    QWidget *deltaCard_ = nullptr;
    QVector<QLabel *> faultCounts_;
    QVector<QLabel *> recordingValues_;
    QVector<QLabel *> temperatureValues_;
    QVector<QLabel *> footerValues_;
    QVector<QString> faultNames_;
    QStackedWidget *stack_ = nullptr;
    QLabel *connection_ = nullptr;
    QLabel *recordState_ = nullptr;
    QLabel *modeHint_ = nullptr;
    QLabel *recordDetail_ = nullptr;
    QPushButton *connectButton_ = nullptr;
    QPushButton *demoButton_ = nullptr;
    QPushButton *recordButton_ = nullptr;
    QPushButton *stopRecordButton_ = nullptr;
    QComboBox *adapterBox_ = nullptr;
    QComboBox *channelBox_ = nullptr;
    QComboBox *baudBox_ = nullptr;
    QComboBox *deviceIndex_ = nullptr;
    QSpinBox *cellCount_ = nullptr;
    QLabel *temperatureTitle_ = nullptr;
    QLineEdit *liveTemperatureCount_ = nullptr;
    QSpinBox *recordLimit_ = nullptr;
    QDoubleSpinBox *highVoltage_ = nullptr;
    QDoubleSpinBox *lowVoltage_ = nullptr;
    QDoubleSpinBox *deltaVoltage_ = nullptr;
    QDoubleSpinBox *chargeOvercurrent_ = nullptr;
    QDoubleSpinBox *dischargeOvercurrent_ = nullptr;
    QDoubleSpinBox *highTemperature_ = nullptr;
    QDoubleSpinBox *lowTemperature_ = nullptr;
    QTableWidget *cellTable_ = nullptr;
    QTableWidget *temperatureTable_ = nullptr;
    QTableWidget *monitorTable_ = nullptr;
    QTableWidget *recordTable_ = nullptr;
    QTableWidget *faultTable_ = nullptr;
    QTableWidget *commandTable_ = nullptr;
    QTimer *manualCycleTimer_ = nullptr;
    QPushButton *manualStartButton_ = nullptr;
    QPushButton *manualStopButton_ = nullptr;
    QLabel *manualSentLabel_ = nullptr;
    quint64 manualSentCount_ = 0;
};
