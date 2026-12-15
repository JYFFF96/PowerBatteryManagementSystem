#include "dashboardwindow.h"
#include "../thirdparty/qcustomplot/qcustomplot.h"
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDateTime>
#include <QDialog>
#include <QDialogButtonBox>
#include <QMenu>
#include <QRegularExpression>
#include <QDoubleSpinBox>
#include <QFile>
#include <QFileInfo>
#include <QSaveFile>
#include <limits>
#include <QFileDialog>
#include <QFormLayout>
#include <QFontMetrics>
#include <QFrame>
#include <QGridLayout>
#include <QHeaderView>
#include <QIcon>
#include <QPixmap>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QRegularExpressionValidator>
#include <QKeyEvent>
#include <QSpinBox>
#include <QMessageBox>
#include <QStatusBar>
#include <QPainter>
#include <QStyle>
#include <QStringConverter>
#include <QPaintEvent>
#include <QPushButton>
#include <QScrollArea>
#include <QSettings>
#include <QStackedWidget>
#include <QTableWidget>
#include <QTextStream>
#include <QTimer>
#include <QVBoxLayout>
#include <QtMath>
#include <cmath>

namespace {
constexpr int defaultProbeCount=12;
int probeCount(const BmsState &state) {
    return state.hasSummary ? qBound(0,state.temperatureCount,64) : defaultProbeCount;
}
const QColor blue("#5ab5ff"), yellow("#f5be43"), purple("#b977ff"), green("#53c98c"), red("#ed645d");
QLabel *label(const QString &value = {}, const QString &role = {}) {
    auto *w = new QLabel(value);
    if (!role.isEmpty()) w->setObjectName(role);
    return w;
}
QPushButton *button(const QString &title, const QString &role = {}) {
    auto *w = new QPushButton(title);
    if (!role.isEmpty()) w->setObjectName(role);
    w->setCursor(Qt::PointingHandCursor);
    return w;
}
QVBoxLayout *vertical(QWidget *parent, int margin = 12) {
    auto *l = new QVBoxLayout(parent);
    l->setContentsMargins(margin,margin,margin,margin);
    l->setSpacing(10);
    return l;
}
QString n(double x, int digits = 2) { return QString::number(x,'f',digits); }
QString canId(quint32 id) { return QString("0x%1").arg(id,8,16,QChar('0')).toUpper().replace("0X","0x"); }
QString bytes(const QByteArray &d) { return QString::fromLatin1(d.toHex(' ').toUpper()); }
const QStringList logColumns={"时间戳","方向","CAN ID","DATA[0..7]","解析","序号","通道","帧格式","帧类型","DLC","间隔(ms)","频率(Hz)","硬件时间戳(原始)"};
QByteArray csvLine(QStringList row) {
    for (QString &field:row) field='"'+field.replace("\"","\"\"")+'"';
    return (row.join(',')+"\r\n").toUtf8();
}
QString location(int module,int index) {
    return QStringLiteral("M%1 #%2").arg(module).arg(index,3,10,QChar('0'));
}
QString rawCode(int code) {
    return "0x"+QString::number(code,16).toUpper().rightJustified(2,'0')+" ("+QString::number(code)+")";
}
QString describe(int fid,const BmsState &s) {
    switch(fid) {
    case 1: return QStringLiteral("%1串，%2路温感，总压%3 V").arg(s.cellCount).arg(s.temperatureCount).arg(n(s.packVoltage,1));
    case 2: return QStringLiteral("%1 A，%2，SOC %3%，SOH %4%，故障码 %5")
        .arg(n(s.currentRawAmps,1),QStringList{"静态","充电","放电"}.value(s.chargeState,"未知"))
        .arg(s.soc).arg(s.soh).arg(rawCode(s.severeFaultCode));
    case 3: return QStringLiteral("最高 %1 V (%2)，最低 %3 V (%4)，压差 %5 mV")
        .arg(n(s.maxCellVoltage,3),location(s.maxCellModule,s.maxCellIndex),n(s.minCellVoltage,3),
             location(s.minCellModule,s.minCellIndex),n((s.maxCellVoltage-s.minCellVoltage)*1000,0));
    case 4: return QStringLiteral("最高 %1℃ (%2)，最低 %3℃ (%4)").arg(s.maxTemperature)
        .arg(location(s.maxTempModule,s.maxTempIndex)).arg(s.minTemperature).arg(location(s.minTempModule,s.minTempIndex));
    case 5: return s.faults.isEmpty()?QStringLiteral("无故障"):s.faults.join("，");
    default:
        const bool temp=fid>=0x46;
        const int width=temp?8:4, start=(fid-(temp?0x46:0x10))*width;
        QStringList fields;
        for(int i=start;i<start+width;++i) {
            if(s.hasSummary && i>=(temp?s.temperatureCount:s.cellCount)) break;
            fields<<QString("#%1=").arg(i+1)+(temp?QString::number(s.temperatures[i])+"℃":n(s.cells[i],3)+" V");
        }
        return fields.isEmpty()?QStringLiteral("超出已配置路数"):fields.join("，");
    }
}
QString classify(quint32 id) {
    // Match the complete TKB BMS CAN ID family before decoding FID.
    // IDs such as 0x1819A1A4 must never be labelled as cell voltage.
    const int fid=tkbFid(id,true,false,8);
    if (fid == 1) return QStringLiteral("FID-01 总压");
    if (fid == 2) return QStringLiteral("FID-02 状态/SOC");
    if (fid == 3) return QStringLiteral("FID-03 单体极值");
    if (fid == 4) return QStringLiteral("FID-04 温度极值");
    if (fid == 5) return QStringLiteral("FID-05 故障");
    if (fid >= 0x10 && fid <= 0x3f) return QStringLiteral("单体电压 FID=%1").arg(fid,0,16).toUpper();
    if (fid >= 0x46 && fid <= 0x4d) return QStringLiteral("温度 FID=%1").arg(fid,0,16).toUpper();
    return QStringLiteral("其他帧");
}
}
// One CAN data byte. Text is always hexadecimal, and editing two digits
// advances to the next cell; Backspace on an empty cell returns to the previous.
class HexByteEdit : public QLineEdit {
public:
    explicit HexByteEdit(QWidget *parent=nullptr) : QLineEdit(parent) {
        setMaxLength(2);
        setValidator(new QRegularExpressionValidator(QRegularExpression("[0-9A-Fa-f]{0,2}"),this));
        setAlignment(Qt::AlignCenter);
        setText(QStringLiteral("00"));
        connect(this,&QLineEdit::textEdited,this,[this](const QString &text){
            if(text.size()==2 && next_) {
                next_->setFocus();
                next_->selectAll();
            }
        });
    }
    void setNext(HexByteEdit *next) {next_=next;}
    void setPrevious(HexByteEdit *previous) {previous_=previous;}
protected:
    void focusInEvent(QFocusEvent *event) override {
        QLineEdit::focusInEvent(event);
        selectAll();
    }
    void keyPressEvent(QKeyEvent *event) override {
        if(event->key()==Qt::Key_Backspace && text().isEmpty() && previous_) {
            previous_->setFocus();
            previous_->selectAll();
            return;
        }
        QLineEdit::keyPressEvent(event);
    }
private:
    HexByteEdit *next_=nullptr;
    HexByteEdit *previous_=nullptr;
};

// All chart widgets use the same QCustomPlot 2.1.1 implementation as mmWaveRadar.
// The widget is owned and painted exclusively by the GUI thread.
class GraphWidget : public QCustomPlot {
public:
    explicit GraphWidget(bool bars, QWidget *parent = nullptr)
        : QCustomPlot(parent), bars_(bars) {
        setMinimumHeight(135);
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
        setBackground(QColor("#0b1017"));
        setAntialiasedElements(QCP::aeNone);
        plotLayout()->setMargins(QMargins(5, 3, 3, 5));
        axisRect()->setBackground(QColor("#0b1017"));
        for (QCPAxis *axis : {xAxis, yAxis}) {
            axis->setBasePen(QPen(QColor("#334155")));
            axis->setTickPen(QPen(QColor("#334155")));
            axis->setSubTickPen(Qt::NoPen);
            axis->setTickLabelColor(QColor("#8597b0"));
            axis->setLabelColor(QColor("#aabbd1"));
            axis->grid()->setPen(QPen(QColor("#273446")));
            axis->grid()->setSubGridVisible(false);
        }
        xAxis->grid()->setVisible(false);
        yAxis->setNumberFormat("f");
        yAxis->setNumberPrecision(2);
        if (!bars_) {
            auto ticker=QSharedPointer<QCPAxisTickerDateTime>(new QCPAxisTickerDateTime);
            ticker->setDateTimeFormat("HH:mm:ss");
            ticker->setTickCount(5);
            xAxis->setTicker(ticker);
            xAxis->setTickLabelRotation(0);
            xAxis->setRange(QDateTime::currentMSecsSinceEpoch()/1000.0-60,
                            QDateTime::currentMSecsSinceEpoch()/1000.0);
            // Overview charts use compact external legend strips, above the axes.
            // Keep QCustomPlot's built-in legend hidden unless explicitly enabled.
            legend->setVisible(false);
            legend->setBrush(QBrush(QColor("#0b1017")));
            legend->setBorderPen(Qt::NoPen);
            legend->setTextColor(QColor("#bacce3"));
            legend->setFont(QFont(QStringLiteral("Microsoft YaHei"),8));
            legend->setIconSize(14,7);
            legend->setIconTextPadding(4);
            legend->setColumnSpacing(10);
            legend->setRowSpacing(0);
        } else {
            auto ticker=QSharedPointer<QCPAxisTickerText>(new QCPAxisTickerText);
            xAxis->setTicker(ticker);
            for (int i=0;i<3;++i) {
                auto *bar=new QCPBars(xAxis,yAxis);
                bar->setPen(Qt::NoPen);
                bar->setBrush(QColor(i==0?"#5ab5ff":i==1?"#ed645d":"#b977ff"));
                barsSeries_.append(bar);
            }
        }
    }

    void enableBuiltInLegend() {
        // Only the full-screen waveform view uses the legend below the plot.
        if (legend->visible())return;
        axisRect()->insetLayout()->take(legend);
        plotLayout()->insertRow(1);
        plotLayout()->addElement(1,0,legend);
        legend->setVisible(true);
        legend->setFillOrder(QCPLayoutGrid::foColumnsFirst);
        legend->setWrap(2);
    }

    void setDualAxis(bool dual) { dualAxis_=dual; }
    void setHistoryWindow(double seconds) { historySeconds_=seconds; }
    // A value label is displayed below every bar instead of every other index.
    void setBarValueDecimals(int decimals) { barValueDecimals_=decimals; }

    void setTimeSeries(const QVector<double> &times,
                       const QVector<QVector<double>> &series,
                       const QVector<QColor> &colors,
                       const QStringList &names) {
        if (bars_)return;
        if (series.size()!=graphCount() || times.size()<lastCount_) {
            clearGraphs();
            for(int i=0;i<series.size();++i) {
                QCPAxis *axis=yAxis;
                if(dualAxis_ && i==1)axis=yAxis2;
                auto *g=addGraph(xAxis,axis);
                g->setPen(QPen(colors.isEmpty()?QColor("#5ab5ff"):colors[i%colors.size()],1.6));
                g->setAdaptiveSampling(true);
                g->setLineStyle(QCPGraph::lsLine);
                g->setName(i<names.size()?names.at(i):QStringLiteral("曲线 %1").arg(i+1));
            }
            lastCount_=0;
            lastKey_=-1;
        }
        if (series.isEmpty() || times.isEmpty()) {
            xAxis->setRange(QDateTime::currentMSecsSinceEpoch()/1000.0-60,
                            QDateTime::currentMSecsSinceEpoch()/1000.0);
            replot(QCustomPlot::rpQueuedReplot);
            return;
        }
        // Per-plot retention: overview 1h, waveform record 2h.
        const double newest=times.last();
        const double cutoff=newest-historySeconds_;
        const double span=qMin(historySeconds_,qMax(60.0,newest-times.first()));
        xAxis->setRange(newest-span,newest);
        for(int k=0;k<series.size();++k) {
            const int maxCount=qMin(times.size(),series[k].size());
            for(int i=0;i<maxCount;++i) {
                if (times[i]<=lastKey_ || times[i]<cutoff)continue;
                const double value=series[k][i];
                graph(k)->addData(times[i],value>-500?value:std::numeric_limits<double>::quiet_NaN());
            }
            graph(k)->data()->removeBefore(cutoff);
        }
        lastKey_=newest;lastCount_=times.size();
        // Use a secondary Y axis only for unlike units (volts vs amps).
        // SOC/SOH and cell min/max share the left axis, avoiding duplicate scales.
        yAxis2->setVisible(dualAxis_ && series.size()>1);
        yAxis2->setNumberFormat("f");
        yAxis2->setNumberPrecision(dualAxis_?1:2);
        yAxis2->setTickLabelColor(colors.size()>1?colors[1]:QColor("#8597b0"));
        yAxis2->setBasePen(QPen(QColor("#334155")));
        yAxis2->grid()->setVisible(false);

        // Constant series (e.g. SOH=96) need a sensible non-zero axis range.
        // Letting QCP auto-range a nearly constant series can create 10^11 ticks.
        auto setRange=[&](QCPAxis *axis,int first,int last) {
            double lo=1e100,hi=-1e100;
            for(int k=first;k<last && k<series.size();++k)
                for(double value:series[k])
                    if(std::isfinite(value) && value>-500) {
                        lo=qMin(lo,value); hi=qMax(hi,value);
                    }
            if(lo>hi) { axis->setRange(0,1);return; }
            const double margin=qMax((hi-lo)*0.08,qMax(0.05,qAbs(hi)*0.005));
            axis->setRange(lo-margin,hi+margin);
        };
        if(dualAxis_ && series.size()>1) {
            setRange(yAxis,0,1);
            setRange(yAxis2,1,2);
        } else {
            setRange(yAxis,0,series.size());
        }
        replot(QCustomPlot::rpQueuedReplot);
    }

    void setSeries(const QVector<QVector<double>> &series,
                   const QVector<QColor> &colors, const QStringList & = {}) {
        if (!bars_)return;
        const auto values=series.isEmpty()?QVector<double>{}:series.first();
        QVector<double> xs[3],ys[3];
        double minValue=1e100,maxValue=-1e100;
        int minIndex=-1;
        for(int i=0;i<values.size();++i) {
            const double v=values[i];
            if(!std::isfinite(v)||v<-500)continue;
            if(v<minValue){minValue=v;minIndex=i;}
            if(v>maxValue){maxValue=v;}
        }
        for(int i=0;i<values.size();++i) {
            const double v=values[i];if(!std::isfinite(v)||v<-500)continue;
            const int index=maxValue==minValue?0:v==maxValue?1:v==minValue?2:0;
            xs[index].append(i+1);ys[index].append(v);
        }
        for(int j=0;j<3;++j) {
            barsSeries_[j]->setData(xs[j],ys[j],true);
            barsSeries_[j]->setWidth(values.size()>48?0.85:0.82);
        }
        xAxis->setRange(0.3,qMax(2,values.size())+0.7);
        const double margin=qMax(0.1,(maxValue-minValue)*0.2);
        if(minIndex>=0)yAxis->setRange(minValue-margin,maxValue+margin);
        else yAxis->setRange(0,1);
        auto ticker=QSharedPointer<QCPAxisTickerText>(new QCPAxisTickerText);
        for(int i=0;i<values.size();++i) {
            const double value=values[i];
            const QString text=(std::isfinite(value) && value>-500)
                ?QString::number(value,'f',barValueDecimals_)
                :QStringLiteral("--");
            ticker->addTick(i+1,text);
        }
        xAxis->setTicker(ticker);
        QFont tickFont=xAxis->tickLabelFont();
        tickFont.setPointSize(8);
        xAxis->setTickLabelFont(tickFont);
        xAxis->setTickLabelRotation(50);
        replot(QCustomPlot::rpQueuedReplot);
    }
private:
    bool bars_;
    bool dualAxis_ = false;
    double historySeconds_=3600.0;
    int barValueDecimals_=2;
    QVector<QCPBars*> barsSeries_;
    int lastCount_=0;
    double lastKey_=-1;
};

DashboardWindow::DashboardWindow(QWidget *parent) : QMainWindow(parent) {
    can_=new CanAdapter(this);
    demoTimer_=new QTimer(this);
    uiTimer_=new QTimer(this);
    clock_.start();
    setupUi();
    connect(can_,&CanAdapter::framesReceived,this,[this](const QVector<CanFrame> &frames){consumeFrames(frames);});
    connect(demoTimer_,&QTimer::timeout,this,[this]{demoTick();});
    connect(uiTimer_,&QTimer::timeout,this,[this]{refreshUi();});
    demoTimer_->setInterval(500);
    uiTimer_->start(250);
    data_=BmsState{};
    updateConnectionText();
    refreshUi();
}
DashboardWindow::~DashboardWindow(){ writer_.finish(); stopManualCycle(); if(can_)can_->close(); }

QWidget *DashboardWindow::panel(const QString &name,QWidget *content) {
    auto *w=new QFrame; w->setObjectName("panel");
    auto *l=vertical(w,12);
    auto *title=label(name,"sectionTitle");
    l->addWidget(title);
    if(content)l->addWidget(content,1);
    return w;
}
QWidget *DashboardWindow::page(QWidget *content) {
    auto *sc=new QScrollArea;
    sc->setWidgetResizable(true);
    sc->setFrameShape(QFrame::NoFrame);
    sc->setWidget(content);
    return sc;
}
QTableWidget *DashboardWindow::table(const QStringList &headers) {
    auto *t=new QTableWidget(0,headers.size());
    t->setHorizontalHeaderLabels(headers);
    t->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    t->verticalHeader()->setVisible(false);
    t->setEditTriggers(QAbstractItemView::NoEditTriggers);
    t->setSelectionBehavior(QAbstractItemView::SelectRows);
    t->setAlternatingRowColors(true);
    t->setShowGrid(false);
    return t;
}

void DashboardWindow::setupUi() {
    setWindowTitle(QStringLiteral("动力电池及管理系统调试软件 v1.0"));
    resize(1540,900);setMinimumSize(1000,640);
    setStyleSheet(R"(
        * {font-family:"Microsoft YaHei";font-size:12px;color:#cbd8ec;}
        QMainWindow, QWidget#root, QScrollArea, QScrollArea>QWidget>QWidget {background:#0b1017;}
        QFrame#header, QFrame#sidebar, QFrame#pageHeader {background:#121923;border-bottom:1px solid #2a3444;}
        QFrame#sidebar {border-right:1px solid #2a3444;border-bottom:0;}
        QFrame#panel {background:#141b26;border:1px solid #303d50;border-radius:7px;}
        QLabel#appTitle {font-size:15px;font-weight:700;color:#f2f6ff;}
        QLabel#sectionTitle {font-weight:600;color:#dbe7fa;}
        QLabel#muted {font-size:11px;color:#768ba9;}
        QLabel#metricValue {font-size:25px;font-weight:700;color:#f1f5ff;}
        QLabel#metricBlue {font-size:25px;font-weight:700;color:#5ab5ff;}
        QLabel#metricYellow {font-size:25px;font-weight:700;color:#f5be43;}
        QLabel#metricPurple {font-size:25px;font-weight:700;color:#b977ff;}
        QLabel#metricGreen {font-size:25px;font-weight:700;color:#53c98c;}
        QLabel#metricRed {font-size:25px;font-weight:700;color:#ed645d;}
        QPushButton {background:#202a3b;border:1px solid #38485e;border-radius:4px;padding:7px 12px;}
        QPushButton:hover {background:#2c405b;border-color:#5aaef7;}
        QPushButton:disabled {color:#607087;background:#1a222e;}
        QPushButton#primary {background:#347bbd;color:white;border-color:#448ecc;}
        QPushButton#danger {background:#68272a;color:white;border-color:#bf4649;}
        QPushButton#nav {text-align:left;background:transparent;border:0;padding:10px 13px;color:#c5d2e5;}
        QPushButton#nav:hover {background:#1b2b40;}
        QPushButton#nav[active="true"] {background:#1d2d43;border:1px solid #32516d;color:#67baff;}
        QComboBox,QSpinBox,QDoubleSpinBox,QLineEdit {background:#1a2433;border:1px solid #3b4d66;
        border-radius:4px;padding:5px 8px;min-height:19px;selection-background-color:#427ab3;}
        QComboBox {color:#eef5ff;padding-right:24px;}
        QComboBox::drop-down {border:0;width:20px;background:#223247;}
        QComboBox QAbstractItemView {
            background-color:#1b2636;color:#eef5ff;border:1px solid #536b89;
            outline:0px;padding:3px;
            selection-background-color:#347bbd;selection-color:#ffffff;
        }
        QComboBox QAbstractItemView::item {min-height:26px;padding:4px 8px;}
        QComboBox QAbstractItemView::item:selected {
            background:#347bbd;color:#ffffff;
        }
        QMessageBox {background-color:#1b2636;}
        QMessageBox QLabel {background:transparent;color:#eef5ff;font-size:13px;}
        QMessageBox QPushButton {
            background:#273b53;color:#ffffff;border:1px solid #536b89;
            min-width:70px;min-height:26px;padding:4px 10px;
        }
        QMessageBox QPushButton:hover {background:#347bbd;border-color:#79baff;}
        QMessageBox QPushButton:pressed {background:#245f95;}
        QTableWidget {background:#121923;alternate-background-color:#151e2b;border:1px solid #2f3b4e;
        gridline-color:#2d3848;selection-background-color:#284563;}
        QHeaderView::section {background:#1c2533;color:#849bbb;border:0;border-bottom:1px solid #354255;
        padding:8px;text-align:left;}
        QScrollBar:vertical {background:#131c28;width:9px;}
        QScrollBar::handle:vertical {background:#3a4a62;border-radius:4px;}
        QCheckBox {spacing:7px;}
    )");
    auto *root=new QWidget;root->setObjectName("root");setCentralWidget(root);
    auto *outer=new QVBoxLayout(root);outer->setSpacing(0);outer->setContentsMargins(0,0,0,0);
    auto *top=new QFrame;top->setObjectName("header");top->setFixedHeight(53);
    auto *hl=new QHBoxLayout(top);hl->setContentsMargins(15,4,15,4);hl->setSpacing(10);
    auto *appLogo=new QLabel;
    appLogo->setFixedSize(28,28);
    appLogo->setPixmap(QApplication::windowIcon().pixmap(28,28));
    hl->addWidget(appLogo);
    hl->addWidget(label(QStringLiteral("动力电池及管理系统调试软件"),"appTitle"));
    hl->addWidget(label(QStringLiteral("v1.0 · TKB BMS CAN 协议"),"muted"));
    hl->addStretch();
    hl->addWidget(label(QStringLiteral("适配器"),"muted"));
    adapterBox_=new QComboBox;
    adapterBox_->addItem(QStringLiteral("USBCAN-II"),4);
    adapterBox_->setMinimumWidth(146);hl->addWidget(adapterBox_);
    hl->addWidget(label(QStringLiteral("设备"),"muted"));
    deviceIndex_=new QComboBox;
    for (int i=0;i<3;++i) deviceIndex_->addItem(QString::number(i),i);
    deviceIndex_->setCurrentIndex(0);
    deviceIndex_->setMinimumWidth(58);hl->addWidget(deviceIndex_);
    hl->addWidget(label(QStringLiteral("通道"),"muted"));
    channelBox_=new QComboBox;
    channelBox_->addItem(QStringLiteral("CAN 1"),0); // UI 1-based, driver 0-based
    channelBox_->addItem(QStringLiteral("CAN 2"),1);
    channelBox_->setCurrentIndex(0);
    channelBox_->setMinimumWidth(100);hl->addWidget(channelBox_);
    hl->addWidget(label(QStringLiteral("波特率"),"muted"));
    baudBox_=new QComboBox;
    baudBox_->addItem(QStringLiteral("250 kbps"),250);
    baudBox_->addItem(QStringLiteral("500 kbps"),500);
    baudBox_->setCurrentIndex(0);
    baudBox_->setToolTip(QStringLiteral("TKB V1.1 默认 250 kbps；500 kbps 供硬件配置测试"));hl->addWidget(baudBox_);
    connectButton_=button(QStringLiteral("● 开始连接"),"primary");hl->addWidget(connectButton_);
#if ENABLE_SIMULATION_BUTTON
    demoButton_=button(QStringLiteral("启动模拟"),"primary");
    hl->addWidget(demoButton_);
#else
    demoButton_=nullptr;
#endif
    connection_=label(QStringLiteral("● 已断开"));hl->addWidget(connection_);
    outer->addWidget(top);

    auto *body=new QHBoxLayout;body->setSpacing(0);body->setContentsMargins(0,0,0,0);
    auto *side=new QFrame;side->setObjectName("sidebar");side->setFixedWidth(185);
    auto *sl=vertical(side,7);sl->setContentsMargins(8,15,8,12);
    struct Nav {const char *text; const char *glyph;};
    const Nav navs[]={
        {"实时总览","▦"},{"单体电压","▥"},{"温度监控","◉"},{"故障诊断","⚠"},
        {"波形记录","∿"},{"报文监视","▤"},{"数据记录","↓"},{"CAN 下发","↑"},{"系统设置","⚙"}
    };
    for(int i=0;i<9;++i) {
        if(i==0||i==4||i==7||i==8)
            sl->addWidget(label(i==0?QStringLiteral("监控"):i==4?QStringLiteral("数据"):i==7?QStringLiteral("命令"):QStringLiteral("配置"),"muted"));
        // Do not prepend Unicode glyphs to the label: different glyph widths
        // shift the text. Render every icon into the same fixed-size pixmap.
        auto *btn=button(QString::fromUtf8(navs[i].text),"nav");
        QPixmap iconPixmap(20,20);
        iconPixmap.fill(Qt::transparent);
        {
            QPainter painter(&iconPixmap);
            painter.setRenderHint(QPainter::Antialiasing);
            painter.setRenderHint(QPainter::TextAntialiasing);
            painter.setPen(QColor("#8fbce8"));
            QFont iconFont(QStringLiteral("Segoe UI Symbol"));
            iconFont.setPixelSize(16);
            painter.setFont(iconFont);
            painter.drawText(iconPixmap.rect(),Qt::AlignCenter,QString::fromUtf8(navs[i].glyph));
        }
        btn->setIcon(QIcon(iconPixmap));
        btn->setIconSize(QSize(20,20));
        btn->setMinimumHeight(42);
        btn->setProperty("active",i==0);
        sl->addWidget(btn);navButtons_<<btn;
        connect(btn,&QPushButton::clicked,this,[this,i]{switchPage(i);});
    }
    sl->addStretch();
    footerValues_<<label("设备 ID: --","muted")<<label("接收帧: 0","muted")<<label("运行时间: 00:00","muted");
    for(auto *l:footerValues_)sl->addWidget(l);
    body->addWidget(side);

    auto *mainArea=new QWidget;auto *mainLayout=new QVBoxLayout(mainArea);
    mainLayout->setContentsMargins(0,0,0,0);mainLayout->setSpacing(0);
    auto *pageHeader=new QFrame;pageHeader->setObjectName("pageHeader");pageHeader->setFixedHeight(38);
    auto *ph=vertical(pageHeader,5);modeHint_=label(QStringLiteral("动力电池及管理系统调试软件 · 实时总览"),"sectionTitle");
    ph->addWidget(modeHint_);mainLayout->addWidget(pageHeader);
    stack_=new QStackedWidget;
    stack_->addWidget(createOverview());
    stack_->addWidget(createCells());
    stack_->addWidget(createTemperatures());
    stack_->addWidget(createFaults());
    stack_->addWidget(createWaveforms());
    stack_->addWidget(createMonitor());
    stack_->addWidget(createRecording());
    stack_->addWidget(createCommands());
    stack_->addWidget(createSettings());
    // Hide the arrow buttons on every spin box while retaining keyboard and mouse-wheel editing.
    for (auto *spin : findChildren<QAbstractSpinBox *>())
        spin->setButtonSymbols(QAbstractSpinBox::NoButtons);
    mainLayout->addWidget(stack_,1);body->addWidget(mainArea,1);outer->addLayout(body,1);
    connect(connectButton_,&QPushButton::clicked,this,[this]{toggleCan();});
#if ENABLE_SIMULATION_BUTTON
    connect(demoButton_,&QPushButton::clicked,this,[this]{demo_?stopDemo():startDemo();});
#endif
}

void DashboardWindow::switchPage(int index) {
    stack_->setCurrentIndex(index);
    const QStringList names={QStringLiteral("实时总览"),QStringLiteral("单体电压"),
    QStringLiteral("温度监控"),QStringLiteral("故障诊断"),QStringLiteral("波形记录"),
    QStringLiteral("报文监视"),QStringLiteral("数据记录"),QStringLiteral("CAN 下发"),QStringLiteral("系统设置")};
    modeHint_->setText(QStringLiteral("动力电池及管理系统调试软件 · ")+names[index]);
    for(int i=0;i<navButtons_.size();++i) {
        navButtons_[i]->setProperty("active",i==index);
        navButtons_[i]->style()->unpolish(navButtons_[i]);
        navButtons_[i]->style()->polish(navButtons_[i]);
    }
}

QWidget *DashboardWindow::createOverview() {
    auto *w=new QWidget;auto *l=vertical(w,14);auto *grid=new QGridLayout;
    const QStringList titles={QStringLiteral("总电压"),QStringLiteral("电流"),
        QStringLiteral("SOC 电量"),QStringLiteral("SOH 健康度"),QStringLiteral("充放电状态"),
        QStringLiteral("单体压差 (ΔV)")};
    const QStringList roles={"metricBlue","metricYellow","metricPurple","metricGreen","metricValue","metricYellow"};
    for(int i=0;i<titles.size();++i) {
        auto *card=new QFrame;card->setObjectName("panel");auto *cl=vertical(card,12);
        cl->addWidget(label(titles[i],"muted"));
        auto *valueRow=new QHBoxLayout;
        valueRow->setContentsMargins(0,0,0,0);
        valueRow->setSpacing(4);
        auto *v=label("--",roles[i]);
        overviewValues_<<v;
        valueRow->addWidget(v,0,Qt::AlignBottom);
        const QStringList units={QStringLiteral("V"),QStringLiteral("A"),QStringLiteral("%"),
                                 QStringLiteral("%"),QString(),QStringLiteral("mV")};
        auto *unit=label(units[i]);
        unit->setStyleSheet("font-size:13px;color:#8496af;");
        overviewUnits_<<unit;
        if(!units[i].isEmpty())
            valueRow->addWidget(unit,0,Qt::AlignBottom);
        valueRow->addStretch(1);
        cl->addLayout(valueRow);
        auto *note=label(QStringLiteral("--"),"muted");
        note->setWordWrap(true);
        overviewNotes_<<note;
        cl->addWidget(note);
        grid->addWidget(card,i/5,i%5);
    }
    l->addLayout(grid);
    // Independent cards, equal width. Title and compact legend share a row.
    auto *charts=new QHBoxLayout;
    charts->setSpacing(12);
    const QStringList plotTitles={
        QStringLiteral("总电压 / 电流实时波形"),
        QStringLiteral("SOC / SOH"),
        QStringLiteral("最高 / 最低单体电压")
    };
    const QStringList legendNames[3]={
        {QStringLiteral("总电压"),QStringLiteral("电流")},
        {QStringLiteral("SOC"),QStringLiteral("SOH")},
        {QStringLiteral("最高电压"),QStringLiteral("最低电压")}
    };
    const QVector<QColor> legendColors[3]={
        {blue,yellow},{purple,green},{red,blue}
    };
    for(int i=0;i<3;++i) {
        auto *card=new QFrame;
        card->setObjectName("panel");
        auto *cardLayout=vertical(card,10);
        cardLayout->setSpacing(6);
        auto *header=new QHBoxLayout;
        header->setSpacing(7);
        header->addWidget(label(plotTitles[i],"sectionTitle"));
        header->addStretch(1);
        for(int j=0;j<legendNames[i].size();++j) {
            auto *line=new QFrame;
            line->setFixedSize(13,2);
            line->setStyleSheet(QStringLiteral("background:%1;border:none;")
                                .arg(legendColors[i][j].name()));
            header->addWidget(line,0,Qt::AlignVCenter);
            auto *caption=label(legendNames[i][j]);
            caption->setStyleSheet("font-size:10px;color:#9eb0c8;");
            header->addWidget(caption,0,Qt::AlignVCenter);
        }
        cardLayout->addLayout(header);
        auto *g=new GraphWidget(false);
        g->setDualAxis(false); // All realtime charts share a single left Y axis
        graphs_<<g;
        cardLayout->addWidget(g,1);
        charts->addWidget(card,1);
    }
    l->addLayout(charts,2);
    auto *bottom=new QHBoxLayout;
    bottom->setSpacing(12);
    const QStringList barTitles={QStringLiteral("单体电压分布 · 24节"),
                                 QStringLiteral("温度分布")};
    for(int i=0;i<2;++i) {
        auto *card=new QFrame;
        card->setObjectName("panel");
        auto *cardLayout=vertical(card,10);
        cardLayout->setSpacing(6);
        auto *header=new QHBoxLayout;
        header->setSpacing(i==1?4:6);
        auto *title=label(barTitles[i],"sectionTitle");
        if(i==1) temperatureTitle_=title;
        header->addWidget(title);
        header->addStretch();
        const QStringList legends={QStringLiteral("最低"),QStringLiteral("最高"),QStringLiteral("正常")};
        const QColor colors[]={purple,red,blue};
        for(int j=0;j<3;++j) {
            auto *swatch=new QFrame;
            swatch->setFixedSize(11,3);
            swatch->setStyleSheet(QStringLiteral("background:%1;border:none;").arg(colors[j].name()));
            header->addWidget(swatch,0,Qt::AlignVCenter);
            auto *legendLabel=label(legends[j]);
            legendLabel->setStyleSheet("font-size:10px;color:#9eb0c8;");
            header->addWidget(legendLabel,0,Qt::AlignVCenter);
        }
        auto *remark=label(i==0
            ?QStringLiteral("过压 3.65V · 欠压 2.75V")
            :QStringLiteral("高温 55°C · 低温 -30°C"));
        if(i==0)cellBarRemark_=remark;
        else {
            tempBarRemark_=remark;
            remark->setWordWrap(false);
            remark->setSizePolicy(QSizePolicy::Minimum,QSizePolicy::Fixed);
            remark->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
        }
        remark->setStyleSheet("font-size:10px;color:#71839c;");
        header->addSpacing(6);
        header->addWidget(remark,0,Qt::AlignVCenter);
        cardLayout->addLayout(header);
        auto *g=new GraphWidget(true);
        g->setBarValueDecimals(i==0?3:0);
        graphs_<<g;
        cardLayout->addWidget(g,1);
        bottom->addWidget(card,i==0 ? 2 : 1);
    }
    l->addLayout(bottom,3);
    return page(w);
}

static QHBoxLayout *metricCards(const QStringList &titles, QVector<QLabel *> &values,
                                QVector<QLabel *> &notes) {
    auto *row=new QHBoxLayout;
    row->setSpacing(12);
    const QStringList roles={"metricRed","metricPurple","metricBlue","metricYellow"};
    for(int i=0;i<4;++i) {
        auto *card=new QFrame;
        card->setObjectName("panel");
        auto *cl=vertical(card,14);
        cl->setSpacing(3);
        cl->addWidget(label(titles[i],"muted"));
        auto *value=label("--",roles[i]);
        value->setStyleSheet("font-family:Consolas,monospace;font-size:23px;font-weight:600;");
        auto *note=label("--","muted");
        note->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
        note->setWordWrap(true);
        values<<value;
        notes<<note;
        cl->addWidget(value);
        cl->addWidget(note);
        row->addWidget(card,1);
    }
    return row;
}

static void highlightMetric(QLabel *value,bool alarm) {
    QWidget *card=value->parentWidget();
    const QString border=alarm?QStringLiteral("QFrame#panel {border:1px solid #f5be43;}"):QString();
    if(card->styleSheet()!=border) card->setStyleSheet(border);
}

QWidget *DashboardWindow::createCells() {
    auto *w=new QWidget;auto *l=vertical(w,14);
    l->addLayout(metricCards({"最高电压","最低电压","平均电压","压差 ΔV"},cellValues_,cellNotes_));
    auto *g=new GraphWidget(true);graphs_<<g;
    g->setBarValueDecimals(3);
    balance_=label("--","muted");l->addWidget(balance_);
    l->addWidget(panel(QStringLiteral("单体电压分布 · 红色最高 / 紫色最低"),g),2);
    cellTable_=table({QStringLiteral("编号"),QStringLiteral("单体电压(V)"),QStringLiteral("偏差(mV)"),QStringLiteral("状态")});
    // Reserve space once. Live alarm text must not resize the other columns.
    cellTable_->horizontalHeader()->setSectionResizeMode(3,QHeaderView::Fixed);
    cellTable_->setColumnWidth(3,cellTable_->fontMetrics().horizontalAdvance(
        QStringLiteral("最低电压 · 本地阈值告警 · BMS 报单体欠压（未指定故障位置）"))+28);
    cellTable_->setWordWrap(false);
    auto *actions=new QWidget;auto *al=new QHBoxLayout(actions);al->setContentsMargins(0,0,0,0);
    al->addWidget(label(QStringLiteral("仅展示已收到的电压数据，未上报显示 --"),"muted"));al->addStretch();
    auto *exp=button(QStringLiteral("导出 CSV"),"primary");al->addWidget(exp);
    connect(exp,&QPushButton::clicked,this,[this]{exportTable(cellTable_,QStringLiteral("cell_voltages.csv"));});
    l->addWidget(actions);
    l->addWidget(cellTable_,4);
    return page(w);
}

QWidget *DashboardWindow::createTemperatures() {
    auto *w=new QWidget;auto *l=vertical(w,14);
    l->addLayout(metricCards({"最高温度","最低温度","平均温度","温差 ΔT"},
                             temperatureValues_,temperatureNotes_));
    auto *g=new GraphWidget(true);graphs_<<g;
    g->setBarValueDecimals(0);
    l->addWidget(panel(QStringLiteral("温度分布 · 红色最高 / 紫色最低"),g),2);
    temperatureTable_=table({QStringLiteral("编号"),QStringLiteral("温度(°C)"),QStringLiteral("与平均偏差(°C)"),QStringLiteral("状态")});
    l->addWidget(temperatureTable_,4);return page(w);
}

QWidget *DashboardWindow::createFaults() {
    auto *w=new QWidget;auto *l=vertical(w,14);
    auto *row=new QHBoxLayout;
    for(const auto &title:{QStringLiteral("电源/绝缘故障"),QStringLiteral("单体/总压故障"),
                          QStringLiteral("温度故障"),QStringLiteral("过流/SOC 故障")}) {
        auto *card=new QFrame;card->setObjectName("panel");auto *cl=vertical(card);
        cl->addWidget(label(title,"muted"));auto *v=label("--","metricValue");
        faultCounts_<<v;cl->addWidget(v);row->addWidget(card);
    }
    l->addLayout(row);
    l->addWidget(label(QStringLiteral("BMS 原始故障 · FID05 (0x02058100) · 与系统设置的本地阈值告警独立"),"sectionTitle"));
    faultSummary_=label("--","muted");l->addWidget(faultSummary_);
    faultTable_=table({QStringLiteral("故障名称"),QStringLiteral("等级"),QStringLiteral("来源字节"),QStringLiteral("状态"),"本次次数","持续(s)"});
    for(const auto &field:faultFields) faultNames_<<QString::fromUtf8(field.name);
    faultTable_->setRowCount(faultNames_.size());
    faultTable_->setMinimumHeight(220);
    l->addWidget(faultTable_,2);
    auto *tools=new QHBoxLayout;
    tools->addWidget(label("故障变化记录 · 最近 2000 条","sectionTitle"));
    tools->addStretch();
    auto *save=button("导出故障记录");
    tools->addWidget(save);l->addLayout(tools);
    events_=table({"时间","来源","故障名称","原等级","现等级","事件","本次次数","已持续(s)"});
    events_->horizontalHeader()->setSectionResizeMode(0,QHeaderView::ResizeToContents);
    events_->setMinimumHeight(150);
    l->addWidget(events_,1);
    connect(save,&QPushButton::clicked,this,[this]{exportTable(events_,"fault_history.csv");});
    return page(w);
}

QWidget *DashboardWindow::createWaveforms() {
    auto *w=new QWidget;
    auto *l=vertical(w,14);

    // One compact header row: plot title left, five inline legends in the middle,
    // controls right. No legend is placed underneath the plotting area.
    auto *chartCard=new QFrame;
    chartCard->setObjectName("panel");
    auto *cardLayout=vertical(chartCard,12);
    auto *header=new QHBoxLayout;
    header->setSpacing(10);
    header->addWidget(label(QStringLiteral("实时趋势 · 最近 2 小时"),"sectionTitle"));
    header->addStretch(1);
    const QStringList names={
        QStringLiteral("总电压 (V)"),QStringLiteral("电流 (A)"),QStringLiteral("SOC (%)"),
        QStringLiteral("最高电压 (V)"),QStringLiteral("最低电压 (V)")
    };
    const QVector<QColor> colors={blue,yellow,purple,green,red};
    for(int i=0;i<names.size();++i) {
        auto *line=new QFrame;
        line->setFixedSize(14,2);
        line->setStyleSheet(QStringLiteral("background:%1;border:none;").arg(colors[i].name()));
        header->addWidget(line,0,Qt::AlignVCenter);
        auto *text=label(names[i]);
        text->setStyleSheet("font-size:10px;color:#9eb0c8;");
        header->addWidget(text,0,Qt::AlignVCenter);
    }
    cardLayout->addLayout(header);
    auto *g=new GraphWidget(false);
    g->setHistoryWindow(7200.0);
    graphs_<<g;
    cardLayout->addWidget(g,1);
    l->addWidget(chartCard,1);

    auto *toolbar=new QHBoxLayout;
    toolbar->addWidget(label(QStringLiteral("保留最近 2 小时 · 500 ms 采样 · 自动清除过期数据"),"muted"));
    toolbar->addStretch();
    auto *pause=button(QStringLiteral("暂停"));
    auto *clear=button(QStringLiteral("清除曲线"));
    toolbar->addWidget(pause);
    toolbar->addWidget(clear);
    l->addLayout(toolbar);
    connect(pause,&QPushButton::clicked,this,[this,pause]{
        waveformPaused_=!waveformPaused_;
        pause->setText(waveformPaused_?QStringLiteral("继续"):QStringLiteral("暂停"));
    });
    connect(clear,&QPushButton::clicked,this,[this]{
        trends_.clear();timestamps_.clear();graphsDirty_=true;updateGraphs();
    });
    return page(w);
}

QWidget *DashboardWindow::createMonitor() {
    auto *w=new QWidget;auto *l=vertical(w,14);
    auto *top=new QHBoxLayout;
    top->addWidget(label(QStringLiteral("RX · BMS→ECU CAN 上报"),"sectionTitle"));
    top->addStretch();
    auto *clear=button(QStringLiteral("清屏"));top->addWidget(clear);
    l->addLayout(top);
    monitorTable_=table(logColumns);
    monitorTable_->horizontalHeader()->setSectionResizeMode(QHeaderView::Interactive);
    monitorTable_->setColumnWidth(0,200);
    monitorTable_->setColumnWidth(3,210);
    monitorTable_->setColumnWidth(4,440);
    monitorTable_->setColumnWidth(12,165);
    l->addWidget(monitorTable_,1);
    connect(clear,&QPushButton::clicked,this,[this]{monitorTable_->setRowCount(0);pendingMonitorRows_.clear();});
    return page(w);
}

QWidget *DashboardWindow::createRecording() {
    auto *w=new QWidget;auto *l=vertical(w,14);
    auto *row=new QHBoxLayout;
    for(const auto &title:{QStringLiteral("录制时长"),QStringLiteral("已录制帧"),QStringLiteral("已写入大小"),QStringLiteral("缓冲区")}) {
        auto *card=new QFrame;card->setObjectName("panel");auto *cl=vertical(card);
        cl->addWidget(label(title,"muted"));auto *v=label("--","metricBlue");
        recordingValues_<<v;cl->addWidget(v);row->addWidget(card);
    }
    l->addLayout(row);
    auto *controls=new QHBoxLayout;
    recordState_=label(QStringLiteral("● 已停止 · 点击开始录制收集原始 CAN 报文"),"muted");
    recordButton_=button(QStringLiteral("▶ 开始录制"),"primary");
    stopRecordButton_=button(QStringLiteral("■ 停止录制"),"danger");
    auto *exportBtn=button(QStringLiteral("导出最近缓冲"));
    controls->addWidget(recordState_);controls->addStretch();
    controls->addWidget(recordButton_);controls->addWidget(stopRecordButton_);controls->addWidget(exportBtn);
    l->addLayout(controls);
    recordTable_=table(logColumns);
    recordTable_->horizontalHeader()->setSectionResizeMode(QHeaderView::Interactive);
    recordTable_->setColumnWidth(0,200);
    recordTable_->setColumnWidth(3,210);
    recordTable_->setColumnWidth(4,440);
    recordTable_->setColumnWidth(12,165);
    l->addWidget(recordTable_,1);
    recordDetail_=label("完整记录持续写入新 CSV 文件，表格仅显示最近 1000 帧。","muted");
    recordDetail_->setWordWrap(true);
    l->addWidget(recordDetail_);
    stopRecordButton_->setEnabled(false);
    connect(recordButton_,&QPushButton::clicked,this,[this]{
        const QString path=QFileDialog::getSaveFileName(this,"新建完整录制文件",
            QDateTime::currentDateTime().toString("'bms_'yyyyMMdd_HHmmss'.csv'"),"CSV (*.csv)",nullptr,QFileDialog::DontConfirmOverwrite);
        if(path.isEmpty()) return;
        if(QFileInfo::exists(path)) {
            QMessageBox::warning(this,"文件已存在","请使用新的文件名，以保留原始记录。");return;
        }
        recordingPath_=path;
        writer_.begin(path,csvLine(logColumns));
        recordingStart_=clock_.elapsed();
        recording_=true;recordedCount_=0;captured_.clear();recordTable_->setRowCount(0);
        recordButton_->setEnabled(false);stopRecordButton_->setEnabled(true);
        recordDetail_->setText("完整 CSV · "+path);
        recordState_->setText("● 正在录制");pendingRecordRows_.clear();});
    connect(stopRecordButton_,&QPushButton::clicked,this,&DashboardWindow::stopRecording);
    connect(exportBtn,&QPushButton::clicked,this,[this]{exportFrames();});
    return page(w);
}

QWidget *DashboardWindow::createCommands() {
    auto *w=new QWidget;auto *l=vertical(w,14);
    auto *hint=label(QStringLiteral("常用命令预设    右键表格可添加自定义 CAN 帧；发送前请确认帧 ID、帧格式及数据符合设备协议。"));
    hint->setWordWrap(true);l->addWidget(hint);
    commandTable_=table({QStringLiteral("序号"),QStringLiteral("命令名称"),QStringLiteral("帧 ID"),
                         QStringLiteral("帧格式"),QStringLiteral("帧类型"),QStringLiteral("数据"),QStringLiteral("操作")});
    commandTable_->setContextMenuPolicy(Qt::CustomContextMenu);
    commandTable_->horizontalHeader()->setSectionResizeMode(0,QHeaderView::ResizeToContents);
    commandTable_->horizontalHeader()->setSectionResizeMode(1,QHeaderView::ResizeToContents);
    commandTable_->horizontalHeader()->setSectionResizeMode(2,QHeaderView::ResizeToContents);
    commandTable_->horizontalHeader()->setSectionResizeMode(3,QHeaderView::ResizeToContents);
    commandTable_->horizontalHeader()->setSectionResizeMode(4,QHeaderView::ResizeToContents);
    commandTable_->horizontalHeader()->setSectionResizeMode(5,QHeaderView::Stretch);
    commandTable_->horizontalHeader()->setSectionResizeMode(6,QHeaderView::ResizeToContents);
    commandTable_->setMinimumHeight(230);l->addWidget(commandTable_,1);

    auto addCommand=[this](const QString &presetName=QString()) {
        QDialog dlg(this);dlg.setWindowTitle(QStringLiteral("添加 CAN 命令"));dlg.setMinimumWidth(440);
        auto *form=new QFormLayout(&dlg);
        auto *nameEdit=new QLineEdit(presetName);
        auto *idEdit=new QLineEdit(QStringLiteral("0x000"));
        auto *frameType=new QComboBox;frameType->addItem(QStringLiteral("数据帧"),0);frameType->addItem(QStringLiteral("远程帧"),1);
        auto *frameFormat=new QComboBox;frameFormat->addItem(QStringLiteral("标准帧"),0);frameFormat->addItem(QStringLiteral("扩展帧"),1);
        auto *dataEdit=new QLineEdit(QStringLiteral("00"));dataEdit->setPlaceholderText(QStringLiteral("例如：01 02 03 04；最多 8 字节"));
        form->addRow(QStringLiteral("命令名称"),nameEdit);form->addRow(QStringLiteral("帧 ID"),idEdit);
        form->addRow(QStringLiteral("帧格式"),frameFormat);form->addRow(QStringLiteral("帧类型"),frameType);
        form->addRow(QStringLiteral("数据"),dataEdit);
        QObject::connect(frameType,qOverload<int>(&QComboBox::currentIndexChanged),&dlg,[dataEdit](int index){dataEdit->setEnabled(index==0);});
        auto *buttons=new QDialogButtonBox(QDialogButtonBox::Ok|QDialogButtonBox::Cancel);
        form->addRow(buttons);QObject::connect(buttons,&QDialogButtonBox::accepted,&dlg,&QDialog::accept);
        QObject::connect(buttons,&QDialogButtonBox::rejected,&dlg,&QDialog::reject);
        if(dlg.exec()!=QDialog::Accepted)return;
        const QString commandName=nameEdit->text().trimmed();QString idText=idEdit->text().trimmed();
        if(commandName.isEmpty()||idText.isEmpty()){QMessageBox::warning(this,QStringLiteral("参数错误"),QStringLiteral("命令名称和帧 ID 不能为空。"));return;}
        if(idText.startsWith(QStringLiteral("0x"),Qt::CaseInsensitive))idText.remove(0,2);
        bool idOk=false;const quint32 id=idText.toUInt(&idOk,16);
        const bool extended=frameFormat->currentData().toInt()==1,remote=frameType->currentData().toInt()==1;
        const quint32 maxId=extended?0x1FFFFFFFu:0x7FFu;
        if(!idOk||id>maxId){QMessageBox::warning(this,QStringLiteral("帧 ID 无效"),extended?QStringLiteral("扩展帧 ID 范围为 0x00000000～0x1FFFFFFF。"):QStringLiteral("标准帧 ID 范围为 0x000～0x7FF。"));return;}
        QByteArray payload;
        if(!remote){
            QString hex=dataEdit->text();hex.remove(QRegularExpression(QStringLiteral("[\\s,;:]+")));
            if(hex.size()%2!=0||hex.size()>16){QMessageBox::warning(this,QStringLiteral("数据无效"),QStringLiteral("数据必须是偶数位十六进制字符串，最多 8 字节。"));return;}
            for(int i=0;i<hex.size();i+=2){bool ok=false;const uint value=hex.mid(i,2).toUInt(&ok,16);if(!ok){QMessageBox::warning(this,QStringLiteral("数据无效"),QStringLiteral("数据只能包含十六进制字符 0～9、A～F。"));return;}payload.append(char(value));}
        }
        const int row=commandTable_->rowCount();commandTable_->insertRow(row);
        auto setCell=[this,row](int col,const QString &value){auto *item=new QTableWidgetItem(value);item->setTextAlignment(col==0?Qt::AlignCenter:Qt::AlignVCenter|Qt::AlignLeft);commandTable_->setItem(row,col,item);};
        setCell(0,QString::number(row+1));setCell(1,commandName);
        setCell(2,QStringLiteral("0x%1").arg(id,extended?8:3,16,QChar('0')).toUpper().replace("0X","0x"));
        setCell(3,extended?QStringLiteral("扩展帧"):QStringLiteral("标准帧"));
        setCell(4,remote?QStringLiteral("远程帧"):QStringLiteral("数据帧"));
        setCell(5,remote?QStringLiteral("—"):bytes(payload));
        auto *sendBtn=button(QStringLiteral("发送"),"primary");auto *deleteBtn=button(QStringLiteral("删除"));
        auto *actions=new QWidget;auto *actionLayout=new QHBoxLayout(actions);
        actionLayout->setContentsMargins(3,2,3,2);actionLayout->setSpacing(5);
        actionLayout->addWidget(sendBtn);actionLayout->addWidget(deleteBtn);commandTable_->setCellWidget(row,6,actions);
        connect(sendBtn,&QPushButton::clicked,this,[this,sendBtn]{
            const int r=commandTable_->indexAt(sendBtn->mapTo(commandTable_->viewport(),QPoint(0,0))).row();if(r<0)return;
            if(!can_||!can_->connected()){QMessageBox::warning(this,QStringLiteral("CAN 未连接"),QStringLiteral("请先连接 CAN 适配器。"));return;}
            QString idText=commandTable_->item(r,2)->text();idText.remove(QStringLiteral("0x"),Qt::CaseInsensitive);
            bool idOk=false;const quint32 id=idText.toUInt(&idOk,16);
            const bool extended=commandTable_->item(r,3)->text()==QStringLiteral("扩展帧");
            const bool remote=commandTable_->item(r,4)->text()==QStringLiteral("远程帧");
            QByteArray payload;
            if(!remote){const QStringList tokens=commandTable_->item(r,5)->text().split(QRegularExpression(QStringLiteral("\\s+")),Qt::SkipEmptyParts);
                for(const QString &token:tokens){bool ok=false;const uint v=token.toUInt(&ok,16);if(!ok||v>255){QMessageBox::warning(this,QStringLiteral("数据错误"),QStringLiteral("表格数据格式错误。"));return;}payload.append(char(v));}}
            if(!idOk||payload.size()>8){QMessageBox::warning(this,QStringLiteral("帧数据错误"),QStringLiteral("帧 ID 或数据长度无效。"));return;}
            const QString summary=QStringLiteral("即将发送 CAN 帧：\nID：%1\n类型：%2\n格式：%3\n数据：%4\n\n请确认该报文符合设备厂家协议。")
                .arg(commandTable_->item(r,2)->text(),remote?QStringLiteral("远程帧"):QStringLiteral("数据帧"),
                     extended?QStringLiteral("扩展帧"):QStringLiteral("标准帧"),remote?QStringLiteral("无"):bytes(payload));
            if(QMessageBox::warning(this,QStringLiteral("确认发送"),summary,QMessageBox::Yes|QMessageBox::No,QMessageBox::No)!=QMessageBox::Yes)return;
            CanFrame frame;frame.id=id;frame.extended=extended;frame.remote=remote;frame.data=payload;QString error;
            if(!can_->send(frame,&error))QMessageBox::critical(this,QStringLiteral("发送失败"),error);
            else statusBar()->showMessage(QStringLiteral("CAN 帧发送成功：%1").arg(commandTable_->item(r,2)->text()),3000);
        });
        connect(deleteBtn,&QPushButton::clicked,this,[this,deleteBtn]{
            const int r=commandTable_->indexAt(deleteBtn->mapTo(commandTable_->viewport(),QPoint(0,0))).row();if(r<0)return;
            commandTable_->removeRow(r);for(int i=0;i<commandTable_->rowCount();++i)commandTable_->item(i,0)->setText(QString::number(i+1));
        });
    };
    connect(commandTable_,&QTableWidget::customContextMenuRequested,this,[this,addCommand](const QPoint &pos){
        QMenu menu(this);
        menu.setStyleSheet(QStringLiteral(
            "QMenu { background-color:#1b2636; color:#eef5ff; border:1px solid #4b6585; padding:5px; font-size:13px; }"
            "QMenu::item { color:#eef5ff; background:transparent; padding:9px 22px; min-width:130px; }"
            "QMenu::item:selected { background:#347bbd; color:#ffffff; border-radius:3px; }"
            "QMenu::item:disabled { color:#748399; }"));
        QAction *add=menu.addAction(QStringLiteral("＋ 添加新数据"));
        if(menu.exec(commandTable_->viewport()->mapToGlobal(pos))==add)addCommand();
    });

    auto *manual=new QWidget;
    auto *manualLayout=vertical(manual,0);
    auto *manualForm=new QFormLayout;
    auto *manualId=new QLineEdit(QStringLiteral("0x000"));
    auto *manualType=new QComboBox;
    manualType->addItem(QStringLiteral("数据帧"),0);
    manualType->addItem(QStringLiteral("远程帧"),1);
    auto *manualFormat=new QComboBox;
    manualFormat->addItem(QStringLiteral("标准帧"),0);
    manualFormat->addItem(QStringLiteral("扩展帧"),1);
    manualForm->addRow(QStringLiteral("帧 ID"),manualId);
    manualForm->addRow(QStringLiteral("帧格式"),manualFormat);
    manualForm->addRow(QStringLiteral("帧类型"),manualType);
    manualLayout->addLayout(manualForm);

    manualLayout->addWidget(label(QStringLiteral("Data[0..7]（每格 00～FF，共 8 字节）"),"muted"));
    auto *bytesRow=new QHBoxLayout;
    bytesRow->setSpacing(6);
    QVector<HexByteEdit*> byteEdits;
    byteEdits.reserve(8);
    for(int i=0;i<8;++i) {
        auto *edit=new HexByteEdit(manual);
        edit->setMinimumWidth(42);
        edit->setToolTip(QStringLiteral("Byte %1").arg(i));
        if(!byteEdits.isEmpty()) {
            edit->setPrevious(byteEdits.last());
            byteEdits.last()->setNext(edit);
        }
        bytesRow->addWidget(edit,1);
        byteEdits.append(edit);
    }
    manualLayout->addLayout(bytesRow);
    connect(manualType,qOverload<int>(&QComboBox::currentIndexChanged),manual,
            [byteEdits](int index){for(auto *edit:byteEdits)edit->setEnabled(index==0);});

    auto *intervalRow=new QHBoxLayout;
    intervalRow->addWidget(label(QStringLiteral("循环间隔"),"muted"));
    auto *intervalSpin=new QSpinBox;
    intervalSpin->setRange(20,60000);
    intervalSpin->setValue(1000);
    intervalSpin->setSingleStep(100);
    intervalSpin->setSuffix(QStringLiteral(" ms"));
    intervalSpin->setButtonSymbols(QAbstractSpinBox::NoButtons);
    intervalRow->addWidget(intervalSpin,1);
    manualLayout->addLayout(intervalRow);

    auto *buttonRow=new QHBoxLayout;
    auto *manualSend=button(QStringLiteral("▶ 单次发送"));
    manualStartButton_=button(QStringLiteral("⟳ 开始循环"),"primary");
    manualStopButton_=button(QStringLiteral("■ 停止循环"),"danger");
    manualSentLabel_=label(QStringLiteral("空闲 · 已发 0 帧"),"muted");
    manualStartButton_->setEnabled(false);
    manualStopButton_->setEnabled(false);
    buttonRow->addWidget(manualSend,1);
    buttonRow->addWidget(manualStartButton_,1);
    buttonRow->addWidget(manualStopButton_,1);
    buttonRow->addWidget(manualSentLabel_);
    manualLayout->addLayout(buttonRow);
    l->addWidget(panel(QStringLiteral("CAN 手动帧构造器"),manual));

    manualCycleTimer_=new QTimer(this);
    manualCycleTimer_->setTimerType(Qt::PreciseTimer);
    const auto buildFrame=[manualId,manualType,manualFormat,byteEdits](CanFrame *frame,QString *error)->bool {
        QString idText=manualId->text().trimmed();
        if(idText.startsWith(QStringLiteral("0x"),Qt::CaseInsensitive))idText.remove(0,2);
        bool ok=false;
        const quint32 id=idText.toUInt(&ok,16);
        const bool extended=manualFormat->currentData().toInt()==1;
        if(!ok || id>(extended?0x1FFFFFFFu:0x7FFu)) {
            if(error)*error=QStringLiteral("帧 ID 不合法，标准帧最大 0x7FF，扩展帧最大 0x1FFFFFFF。");
            return false;
        }
        frame->id=id;
        frame->extended=extended;
        frame->remote=manualType->currentData().toInt()==1;
        frame->data.clear();
        if(!frame->remote) {
            for(auto *edit:byteEdits) {
                const QString value=edit->text().trimmed();
                bool byteOk=false;
                const uint byte=value.toUInt(&byteOk,16);
                if(!byteOk || value.size()!=2 || byte>255) {
                    if(error)*error=QStringLiteral("Data[0..7] 每格必须是两位 00～FF 的十六进制数据。");
                    return false;
                }
                frame->data.append(char(byte));
            }
        }
        return true;
    };

    // Both send modes use the same validation and ControlCAN transmit path.
    // The actual CAN payload is rebuilt each tick, so edits apply next tick.
    const auto sendNow=[this,buildFrame](bool popupOnError)->bool {
        if(!can_ || !can_->connected()) {
            if(popupOnError)QMessageBox::warning(this,QStringLiteral("CAN 未连接"),QStringLiteral("请先连接 CAN 适配器。"));
            return false;
        }
        CanFrame frame;QString error;
        if(!buildFrame(&frame,&error) || !can_->send(frame,&error)) {
            if(popupOnError)QMessageBox::warning(this,QStringLiteral("CAN 发送失败"),error);
            else statusBar()->showMessage(QStringLiteral("循环发送已停止：")+error,5000);
            return false;
        }
        ++manualSentCount_;
        if(manualSentLabel_)manualSentLabel_->setText(
            QStringLiteral("%1 · 已发 %2 帧")
                .arg(manualCycleTimer_&&manualCycleTimer_->isActive()?QStringLiteral("循环中"):QStringLiteral("空闲"))
                .arg(manualSentCount_));
        return true;
    };
    connect(manualSend,&QPushButton::clicked,this,[this,sendNow]{sendNow(true);});
    connect(manualStartButton_,&QPushButton::clicked,this,[this,intervalSpin,buildFrame] {
        if(!can_||!can_->connected()||manualCycleTimer_->isActive())return;
        CanFrame validation;QString error;
        if(!buildFrame(&validation,&error)) {
            QMessageBox::warning(this,QStringLiteral("参数错误"),error);
            return;
        }
        manualCycleTimer_->start(intervalSpin->value());
        manualStartButton_->setEnabled(false);
        manualStopButton_->setEnabled(true);
        manualSentLabel_->setText(QStringLiteral("循环中 · 已发 %1 帧").arg(manualSentCount_));
    });
    connect(manualStopButton_,&QPushButton::clicked,this,[this]{stopManualCycle();});
    connect(manualCycleTimer_,&QTimer::timeout,this,[this,sendNow] {
        if(!sendNow(false))stopManualCycle();
    });
    return page(w);
}

QWidget *DashboardWindow::createSettings() {
    auto *w=new QWidget;
    auto *layout=vertical(w,14);
    auto *cols=new QHBoxLayout;
    cols->setSpacing(14);
    auto *left=new QVBoxLayout;
    auto *right=new QVBoxLayout;
    left->setSpacing(14);right->setSpacing(14);

    // Show the actual top-bar communication selection. These values are
    // read-only here: the toolbar remains the single place to configure CAN.
    auto *comm=new QWidget;
    auto *commForm=new QFormLayout(comm);
    commForm->setSpacing(10);
    auto commField=[commForm](const QString &title) {
        auto *edit=new QLineEdit;
        edit->setReadOnly(true);
        edit->setFocusPolicy(Qt::NoFocus);
        edit->setMinimumWidth(220);
        commForm->addRow(title,edit);
        return edit;
    };
    auto *commAdapter=commField(QStringLiteral("适配器"));
    auto *commDevice=commField(QStringLiteral("设备编号"));
    auto *commChannel=commField(QStringLiteral("CAN 通道"));
    auto *commBaud=commField(QStringLiteral("波特率"));
    auto updateComm=[this,commAdapter,commDevice,commChannel,commBaud] {
        commAdapter->setText(adapterBox_->currentText());
        commDevice->setText(deviceIndex_->currentText());
        commChannel->setText(channelBox_->currentText());
        commBaud->setText(baudBox_->currentText());
    };
    connect(adapterBox_,qOverload<int>(&QComboBox::currentIndexChanged),comm,updateComm);
    connect(deviceIndex_,qOverload<int>(&QComboBox::currentIndexChanged),comm,updateComm);
    connect(channelBox_,qOverload<int>(&QComboBox::currentIndexChanged),comm,updateComm);
    connect(baudBox_,qOverload<int>(&QComboBox::currentIndexChanged),comm,updateComm);
    updateComm();
    left->addWidget(panel(QStringLiteral("通讯参数（与顶部 CAN 工具栏同步）"),comm));

    // These are local visual alarm thresholds, NOT BMS protection commands.
    auto *threshold=new QWidget;
    auto *tf=new QFormLayout(threshold);
    tf->setSpacing(10);
    auto thresholdField=[tf](const QString &title,double low,double high,double value,const QString &unit) {
        auto *spin=new QDoubleSpinBox;
        spin->setDecimals(0);
        spin->setRange(low,high);
        spin->setSingleStep(1);
        spin->setValue(value);
        spin->setSuffix(QStringLiteral(" ")+unit);
        tf->addRow(title,spin);
        return spin;
    };
    highVoltage_=thresholdField(QStringLiteral("单体过压"),0,6000,3650,QStringLiteral("mV"));
    lowVoltage_=thresholdField(QStringLiteral("单体欠压"),0,6000,2750,QStringLiteral("mV"));
    deltaVoltage_=thresholdField(QStringLiteral("压差告警"),0,6000,120,QStringLiteral("mV"));
    highTemperature_=thresholdField(QStringLiteral("高温告警"),-50,200,55,QStringLiteral("°C"));
    lowTemperature_=thresholdField(QStringLiteral("低温告警"),-50,200,-30,QStringLiteral("°C"));
    chargeOvercurrent_=thresholdField(QStringLiteral("充电过流"),0,5000,300,QStringLiteral("A"));
    dischargeOvercurrent_=thresholdField(QStringLiteral("放电过流"),0,5000,500,QStringLiteral("A"));
    left->addWidget(panel(QStringLiteral("告警阈值（磷酸铁锂 LFP · 仅本地提示）"),threshold));

    // Fixed display values matching this battery configuration. The 4 probes
    // belong to the reference setup; the CAN protocol may report other counts.
    auto *battery=new QWidget;
    auto *bf=new QFormLayout(battery);
    bf->setSpacing(10);
    auto batteryField=[bf](const QString &title,const QString &value) {
        auto *edit=new QLineEdit(value);
        edit->setReadOnly(true);
        edit->setFocusPolicy(Qt::NoFocus);
        edit->setMinimumWidth(220);
        bf->addRow(title,edit);
    };
    batteryField(QStringLiteral("单体数量"),QStringLiteral("24"));
    liveTemperatureCount_=new QLineEdit(QStringLiteral("等待 BMS 报文"));
    liveTemperatureCount_->setReadOnly(true);
    liveTemperatureCount_->setFocusPolicy(Qt::NoFocus);
    liveTemperatureCount_->setMinimumWidth(220);
    bf->addRow(QStringLiteral("温度路数（BMS 实测）"),liveTemperatureCount_);
    batteryField(QStringLiteral("总电压额定"),QStringLiteral("76.8 V"));
    batteryField(QStringLiteral("单体内阻"),QStringLiteral("2.0 mΩ"));
    batteryField(QStringLiteral("额定容量"),QStringLiteral("50 Ah"));
    // Simulation uses the reference battery specification as well.
    cellCount_=new QSpinBox(w);cellCount_->setRange(24,24);cellCount_->setValue(24);cellCount_->hide();
    right->addWidget(panel(QStringLiteral("电池参数（额定参数固定 · 温度路数来自 BMS）"),battery));

    auto *sampling=new QWidget;
    auto *sf=new QFormLayout(sampling);
    sf->setSpacing(10);
    sf->addRow(QStringLiteral("FID 0x01～0x05"),label(QStringLiteral("400 ms（协议参考）")));
    sf->addRow(QStringLiteral("FID 0x10～0x3F"),label(QStringLiteral("500 ms（协议参考）")));
    sf->addRow(QStringLiteral("FID 0x46～0x4D"),label(QStringLiteral("600 ms（协议参考）")));
    sf->addRow(QStringLiteral("波形采样"),label(QStringLiteral("500 ms（软件）")));
    recordLimit_=new QSpinBox;
    recordLimit_->setRange(100,100000);
    recordLimit_->setSingleStep(500);
    recordLimit_->setValue(5000);
    sf->addRow(QStringLiteral("数据记录缓冲（帧）"),recordLimit_);
    right->addWidget(panel(QStringLiteral("采集周期与缓冲"),sampling));

    auto *actions=new QHBoxLayout;
    auto *restore=button(QStringLiteral("恢复默认"));
    auto *save=button(QStringLiteral("保存配置"),"primary");
    actions->addStretch();actions->addWidget(restore);actions->addWidget(save);
    right->addLayout(actions);
    cols->addLayout(left,1);cols->addLayout(right,1);
    layout->addLayout(cols);layout->addStretch();

    const auto load=[this](bool defaults) {
        QSettings settings("PowerBatteryManagementSystem","Dashboard");
        auto val=[&](const char *key,double fallback) {
            return defaults?fallback:settings.value(QLatin1String(key),fallback).toDouble();
        };
        highVoltage_->setValue(val("highVoltage",3650));
        lowVoltage_->setValue(val("lowVoltage",2750));
        deltaVoltage_->setValue(val("deltaVoltage",120));
        highTemperature_->setValue(val("highTemperature",55));
        lowTemperature_->setValue(val("lowTemperature",-30));
        chargeOvercurrent_->setValue(val("chargeOvercurrent",300));
        dischargeOvercurrent_->setValue(val("dischargeOvercurrent",500));
        cellCount_->setValue(24);
        recordLimit_->setValue(int(val("recordLimit",5000)));
        maxFrames_=recordLimit_->value();
        displayDirty_=true;
        refreshUi();
    };
    // Refresh alarms immediately when edited, including when CAN is idle.
    for(auto *spin:{highVoltage_,lowVoltage_,deltaVoltage_,highTemperature_,
                    lowTemperature_,chargeOvercurrent_,dischargeOvercurrent_}) {
        connect(spin,qOverload<double>(&QDoubleSpinBox::valueChanged),this,[this](double) {
            displayDirty_=true;
            refreshUi();
        });
    }
    load(false);
    connect(restore,&QPushButton::clicked,this,[load]{load(true);});
    connect(save,&QPushButton::clicked,this,[this] {
        if(highVoltage_->value()<=lowVoltage_->value()
           ||highTemperature_->value()<=lowTemperature_->value()) {
            QMessageBox::warning(this,QStringLiteral("阈值设置不合理"),
                QStringLiteral("过压阈值必须大于欠压阈值，高温阈值必须大于低温阈值。"));
            return;
        }
        QSettings settings("PowerBatteryManagementSystem","Dashboard");
        settings.setValue("highVoltage",highVoltage_->value());
        settings.setValue("lowVoltage",lowVoltage_->value());
        settings.setValue("deltaVoltage",deltaVoltage_->value());
        settings.setValue("highTemperature",highTemperature_->value());
        settings.setValue("lowTemperature",lowTemperature_->value());
        settings.setValue("chargeOvercurrent",chargeOvercurrent_->value());
        settings.setValue("dischargeOvercurrent",dischargeOvercurrent_->value());
        settings.setValue("recordLimit",recordLimit_->value());
        settings.remove("cells");settings.remove("temps"); // no longer configurable
        maxFrames_=recordLimit_->value();
        QMessageBox::information(this,QStringLiteral("保存成功"),
            QStringLiteral("本地告警阈值与缓冲设置已保存，不向 BMS 下发保护参数。"));
    });
    return page(w);
}

void DashboardWindow::stopManualCycle() {
    if(manualCycleTimer_)manualCycleTimer_->stop();
    if(manualStartButton_)manualStartButton_->setEnabled(can_&&can_->connected());
    if(manualStopButton_)manualStopButton_->setEnabled(false);
    if(manualSentLabel_)manualSentLabel_->setText(
        QStringLiteral("空闲 · 已发 %1 帧").arg(manualSentCount_));
}

void DashboardWindow::toggleCan() {
    if(can_->connected()) {
        stopManualCycle();
        can_->close();resetSession();
        adapterBox_->setEnabled(true);channelBox_->setEnabled(true);
        deviceIndex_->setEnabled(true);baudBox_->setEnabled(true);
        updateConnectionText();refreshUi();return;
    }
    stopDemo();
    refreshUi();
    QString error;
    if(!can_->open(adapterBox_->currentData().toInt(),deviceIndex_->currentData().toInt(),channelBox_->currentData().toInt(),baudBox_->currentData().toInt(),&error)) {
        QMessageBox::warning(this,QStringLiteral("CAN 连接失败"),error+
            QStringLiteral("\n确认同目录有对应架构的 ControlCAN.dll，并已安装驱动。"));
        updateConnectionText();return;
    }
    adapterBox_->setEnabled(false);channelBox_->setEnabled(false);
    deviceIndex_->setEnabled(false);baudBox_->setEnabled(false);
    updateConnectionText();
    if(manualStartButton_)manualStartButton_->setEnabled(true);
    refreshUi();
}
void DashboardWindow::startDemo() {
    if(can_->connected()) return;
    resetSession();
    demo_=true;demoStep_=0;demoTimer_->start();
    demoButton_->setText(QStringLiteral("停止模拟"));
    updateConnectionText();demoTick();
}
void DashboardWindow::stopDemo() {
    demo_=false;demoTimer_->stop();resetSession();
    if(demoButton_)demoButton_->setText(QStringLiteral("启动模拟"));
    updateConnectionText();
}
void DashboardWindow::updateConnectionText() {
    if (can_ && can_->connected()) {
        connectButton_->setText(QStringLiteral("● 断开连接"));
        connectButton_->setObjectName("danger");
        const auto status=telemetry_.status(clock_.elapsed());
        connection_->setText(QStringList{"● 已连接 · 等待数据","● BMS 通信正常","● 部分数据超时","● BMS 通信中断"}.at(status));
        connection_->setStyleSheet(status==Telemetry::Online?"color:#55cd90;":
            status==Telemetry::Offline?"color:#ed645d;":"color:#f5be43;");
        if(demoButton_)demoButton_->setEnabled(false);
    } else {
        connectButton_->setText(QStringLiteral("● 开始连接"));
        connectButton_->setObjectName("primary");
        connection_->setText(demo_?QStringLiteral("● 模拟数据"):QStringLiteral("● 已断开"));
        connection_->setStyleSheet("color:#ed645d;");
        if(demoButton_)demoButton_->setEnabled(true);
    }
    // Qt style sheets need repolish when the button's objectName changes.
    connectButton_->style()->unpolish(connectButton_);
    connectButton_->style()->polish(connectButton_);
}
void DashboardWindow::demoTick() {
    if(!demo_)return;
    ++demoStep_;
    const int count=cellCount_->value(), tempCount=defaultProbeCount;
    QVector<int> voltages; int sumMv=0,maxMv=0,minMv=65535,maxIdx=0,minIdx=0;
    for(int i=0;i<count;++i) {
        const int mv=qRound(3200+50*std::sin(demoStep_*0.08+i*0.32)+8*std::cos(i*0.9));
        voltages<<mv;sumMv+=mv;
        if(mv>maxMv){maxMv=mv;maxIdx=i;}
        if(mv<minMv){minMv=mv;minIdx=i;}
    }
    QVector<int> temperatures;
    int maxT=-100,minT=100,maxTi=0,minTi=0;
    for(int i=0;i<tempCount;++i){
        const int t=qRound(27+3*std::sin(demoStep_*0.06+i));
        temperatures<<t;
        if(t>maxT){maxT=t;maxTi=i;}
        if(t<minT){minT=t;minTi=i;}
    }
    auto make=[this](int fid,QByteArray d){
        CanFrame f;f.id=0x02008100u|(quint32(fid)<<16);f.extended=true;f.data=d;
        addFrame(f,QStringLiteral("SIM"));
    };
    auto set16=[](QByteArray &d,int offset,int value){
        d[offset]=char((value>>8)&255);d[offset+1]=char(value&255);
    };
    QByteArray d(8,char(0));
    d[0]=char(count);d[1]=char(tempCount);set16(d,2,qRound(sumMv/100.0));make(0x01,d);
    d.fill(char(0));set16(d,0,qRound(260+40*std::sin(demoStep_*0.07)));
    d[2]=char(2);d[3]=char(qBound(0,79-demoStep_/60,100));d[4]=char(96);make(0x02,d);
    d.fill(char(0));set16(d,0,maxMv);d[2]=char(1);d[3]=char(maxIdx+1);
    set16(d,4,minMv);d[6]=char(1);d[7]=char(minIdx+1);make(0x03,d);
    d.fill(char(0));d[0]=char(maxT+50);d[1]=char(1);d[2]=char(maxTi+1);
    d[3]=char(minT+50);d[4]=char(1);d[5]=char(minTi+1);make(0x04,d);
    d.fill(char(0));make(0x05,d);
    for(int i=0;i<count;i+=4){
        d.fill(char(0));
        for(int j=0;j<4&&i+j<count;++j)set16(d,2*j,voltages[i+j]);
        make(0x10+i/4,d);
    }
    for(int i=0;i<tempCount;i+=8){
        d.fill(char(0));
        for(int j=0;j<8&&i+j<tempCount;++j)d[j]=char(temperatures[i+j]+50);
        make(0x46+i/8,d);
    }
    data_=protocol_.state();
    appendSample();refreshUi();
}
void DashboardWindow::resetSession() {
    protocol_.reset();
    data_=BmsState{};
    telemetry_=Telemetry(clock_.elapsed());
    previous_.clear();
    history_={};
    faultStale_=false;
    liveDataDirty_=false;
    displayDirty_=graphsDirty_=true;
    if (!timestamps_.isEmpty()) appendSample(true);
}

void DashboardWindow::expireData(qint64 now) {
    data_=protocol_.state();
    auto fresh=[&](int id){return telemetry_.fresh(id,now);};
    data_.hasSummary &= fresh(1);
    data_.hasStatus &= fresh(2);
    data_.hasCellExtremes &= fresh(3);
    data_.hasTempExtremes &= fresh(4);
    faultStale_=data_.hasFaultFrame && !fresh(5);
    data_.hasFaultFrame &= fresh(5);
    for(int i=0;i<data_.cells.size();++i)
        if(!fresh(16+i/4)) data_.cells[i]=-1;
    for(int i=0;i<data_.temperatures.size();++i)
        if(!fresh(70+i/8)) data_.temperatures[i]=-999;
}

void DashboardWindow::trackFaults(qint64 now,const QString &stamp) {
    for(int i=0;i<faultCount;++i) {
        auto &h=history_[i];
        const int old=h.level, level=protocol_.state().levels[i];
        const auto start=h.since;
        if(!h.change(level,now)) continue;
        const QString event=old<0?"首次检测":!level?"恢复":!old?"产生":level>old?"升级":"降级";
        const QStringList row={stamp,demo_?"模拟":"CAN",faultNames_[i],old<0?QString("--"):QString::number(old),
            QString::number(level),event,QString::number(h.occurrences),start<0?"0":n((now-start)/1000.,1)};
        events_->insertRow(0);
        for(int j=0;j<row.size();++j) events_->setItem(0,j,new QTableWidgetItem(row[j]));
        if(events_->rowCount()>2000) events_->removeRow(2000);
    }
}

void DashboardWindow::consumeFrames(const QVector<CanFrame> &frames) {
    if(!can_->connected())return;
    for(const auto &frame:frames)
        if(frame.session==can_->session()) addFrame(frame,QStringLiteral("RX"));
}

void DashboardWindow::addFrame(const CanFrame &f,const QString &direction) {
    ++receiveCount_;
    const auto now=f.receivedMs<0?clock_.elapsed():f.receivedMs-clock_.msecsSinceReference();
    const auto stamp=QDateTime::fromMSecsSinceEpoch(f.wallMs?f.wallMs:QDateTime::currentMSecsSinceEpoch())
        .toString("yyyy-MM-dd HH:mm:ss.zzz");
    const int fid=(f.id>>16)&255;
    const auto priorFault=telemetry_.seen[5];
    QString detail=classify(f.id);
    if(protocol_.parse(f)) {
        const auto &s=protocol_.state();
        telemetry_.receive(fid,now,s.cellCount,s.temperatureCount);
        if(fid==5) {
            // Exclude unobserved intervals from active-fault durations.
            if(priorFault>=0 && now-priorFault>=Telemetry::timeout(5))
                for(auto &h:history_) if(h.since>=0) h.since+=now-priorFault;
            trackFaults(now,stamp);
        }
        detail+=" · "+describe(fid,s);
        liveDataDirty_=displayDirty_=true;
    } else if(f.remote || !f.extended || f.data.size()!=8) {
        detail=f.remote?"远程帧":"未解析";
    }
    const quint32 key=f.id|(f.extended?0x80000000u:0u)|(f.remote?0x40000000u:0u);
    const qint64 dt=previous_.contains(key)?now-previous_.value(key):-1;
    previous_[key]=now;
    const QStringList record={stamp,direction,canId(f.id),bytes(f.data),detail,QString::number(++sequence_),
        demo_?"SIM":channelBox_->currentText(),f.extended?"扩展帧":"标准帧",f.remote?"远程帧":"数据帧",
        QString::number(f.dlc<0?int(f.data.size()):f.dlc),dt<0?"":QString::number(dt),
        dt>0?n(1000./dt):"",f.hardwareTick<0?"":QString::number(f.hardwareTick)};
    pendingMonitorRows_.append(record);
    if(pendingMonitorRows_.size()>1000)
        pendingMonitorRows_.remove(0,pendingMonitorRows_.size()-1000);
    if(recording_) {
        ++recordedCount_;
        writer_.append(csvLine(record));
        captured_.append(record);
        if(captured_.size()>maxFrames_)captured_.remove(0,captured_.size()-maxFrames_);
        pendingRecordRows_.append(record);
        if(pendingRecordRows_.size()>1000)
            pendingRecordRows_.remove(0,pendingRecordRows_.size()-1000);
    }
}

void DashboardWindow::flushFrameRows() {
    // Keep the total widget row count bounded and amortize per-item allocations.
    auto flush=[](QTableWidget *table,QVector<QStringList> &pending,int maxRows) {
        if(!table||pending.isEmpty())return;
        if(!table->isVisible()) {
            // The raw rows remain in the bounded queue until the page is viewed.
            return;
        }
        table->setUpdatesEnabled(false);
        const int batch=qMin(150,pending.size());
        for(int i=0;i<batch;++i) {
            const auto &record=pending[i];
            const int row=table->rowCount();
            table->insertRow(row);
            for(int col=0;col<record.size();++col)
                table->setItem(row,col,new QTableWidgetItem(record[col]));
        }
        pending.remove(0,batch);
        const int excess=table->rowCount()-maxRows;
        for(int i=0;i<excess;++i)table->removeRow(0);
        table->setUpdatesEnabled(true);
        table->scrollToBottom();
    };
    flush(monitorTable_,pendingMonitorRows_,1000);
    flush(recordTable_,pendingRecordRows_,1000);
}

void DashboardWindow::appendSample(bool force) {
    if(waveformPaused_ && !force)return;
    const double now=QDateTime::currentMSecsSinceEpoch()/1000.0;
    if(!timestamps_.isEmpty() && now<=timestamps_.last())return;
    double maxV=-999,minV=-999;
    if(data_.hasCellExtremes){maxV=data_.maxCellVoltage;minV=data_.minCellVoltage;}
    const QVector<double> sample={
        data_.hasSummary?data_.packVoltage:-999,
        data_.hasStatus?data_.currentRawAmps:-999,
        data_.hasStatus?double(data_.soc):-999,
        data_.hasStatus?double(data_.soh):-999,maxV,minV
    };
    if(trends_.size()!=sample.size())trends_=QVector<QVector<double>>(sample.size());
    timestamps_.append(now);
    for(int i=0;i<sample.size();++i)trends_[i].append(sample[i]);
    // Keep a two-hour common source buffer; overview plots independently show
    // the most recent hour while the waveform page shows both hours.
    int expired=0;
    while(expired<timestamps_.size() && timestamps_[expired]<now-7200.0)++expired;
    if(expired>0) {
        timestamps_.remove(0,expired);
        for(auto &series:trends_)series.remove(0,expired);
    }
    graphsDirty_=true;
}
void DashboardWindow::updateGraphs() {
    if(!graphsDirty_ || graphs_.size()!=8)return;
    graphsDirty_=false;
    auto history=[this](std::initializer_list<int> indices) {
        QVector<QVector<double>> result;
        for(int i:indices)
            result<<((i<trends_.size())?trends_[i]:QVector<double>{});
        return result;
    };
    graphs_[0]->setTimeSeries(timestamps_,history({0,1}),{blue,yellow},
        {QStringLiteral("总电压 (V)"),QStringLiteral("电流 (A)")});
    graphs_[1]->setTimeSeries(timestamps_,history({2,3}),{purple,green},
        {QStringLiteral("SOC (%)"),QStringLiteral("SOH (%)")});
    graphs_[2]->setTimeSeries(timestamps_,history({4,5}),{red,blue},
        {QStringLiteral("最高单体电压 (V)"),QStringLiteral("最低单体电压 (V)")});
    QVector<double> cells(24,-999.0),temp(probeCount(data_),-999.0);
    for(int i=0;i<24;++i) {
        if(data_.hasSummary && i<data_.cellCount && data_.cells[i]>=0)
            cells[i]=data_.cells[i];
    }
    for(int i=0;i<temp.size();++i) {
        if(data_.hasSummary && data_.temperatures[i]!=-999)
            temp[i]=double(data_.temperatures[i]);
    }
    graphs_[3]->setSeries({cells},{blue});
    graphs_[4]->setSeries({temp},{blue});
    graphs_[5]->setSeries({cells},{blue});
    graphs_[6]->setSeries({temp},{blue});
    graphs_[7]->setTimeSeries(timestamps_,history({0,1,2,4,5}),{blue,yellow,purple,green,red},
        {QStringLiteral("总电压 (V)"),QStringLiteral("电流 (A)"),
         QStringLiteral("SOC (%)"),QStringLiteral("最高电压 (V)"),
         QStringLiteral("最低电压 (V)")});
}
void DashboardWindow::updateFaults() {
    int counts[4]={0,0,0,0};
    const auto now=clock_.elapsed();
    const auto last=telemetry_.seen[5];
    const int highest=*std::max_element(data_.levels.cbegin(),data_.levels.cend());
    faultSummary_->setText(QStringLiteral("最严重故障码 %1   ·   FID05 %2   ·   最近更新 %3")
        .arg(data_.hasStatus?rawCode(data_.severeFaultCode):"--",
             faultStale_?"已超时，保留上次等级":data_.hasFaultFrame?
             QString("%1 项，最高 %2 级").arg(data_.faults.size()).arg(highest):"等待报文",
             last<0?"--":n((now-last)/1000.,1)+" 秒前"));
    for(int i=0;i<faultCount;++i) {
        const QString name=QString::fromUtf8(faultFields[i].name);
        const int level=data_.hasFaultFrame || faultStale_?data_.levels[i]:-1;
        const auto &h=history_[i];
        if(level>0)counts[i<4?0:i<8?1:i<10?2:3]++;
        QStringList row={name,level<0?QStringLiteral("--"):QString::number(level),
            QStringLiteral("BYTE%1 bit[%2:%3]").arg(faultFields[i].byte+1).arg(faultFields[i].shift+1).arg(faultFields[i].shift),
            faultStale_?"超时 · 上次值":level<0?"未收到":level==0?"无故障":QString("%1级故障").arg(level),
            QString::number(h.occurrences),h.since<0?"--":n(((faultStale_?last:now)-h.since)/1000.,1)};
        for(int j=0;j<row.size();++j){
            auto *item=faultTable_->item(i,j);
            if(!item){item=new QTableWidgetItem;faultTable_->setItem(i,j,item);}
            item->setText(row[j]);
            item->setForeground(level>0?(level==3?red:yellow):QColor("#a9c4dc"));
        }
    }
    for(int i=0;i<4;++i)faultCounts_[i]->setText(data_.hasFaultFrame?QString::number(counts[i])+QStringLiteral(" 项"):QStringLiteral("--"));
}
void DashboardWindow::refreshUi() {
    updateConnectionText();
    const qint64 nowMs=clock_.elapsed();
    refreshRecording();
    if(can_->connected()) {
        const auto before=data_;
        expireData(nowMs);
        const bool lostSignal=(before.hasSummary && !data_.hasSummary) ||
            (before.hasStatus && !data_.hasStatus) || (before.hasCellExtremes && !data_.hasCellExtremes);
        if(lostSignal) appendSample(true);
        displayDirty_=true;
        if(before.hasSummary!=data_.hasSummary || before.hasStatus!=data_.hasStatus ||
           before.hasCellExtremes!=data_.hasCellExtremes || before.hasTempExtremes!=data_.hasTempExtremes ||
           before.cells!=data_.cells || before.temperatures!=data_.temperatures) {
            graphsDirty_=liveDataDirty_=true;
        }
    }
    // Expire samples even if reception stops or the waveform is paused.
    const double cutoff=QDateTime::currentMSecsSinceEpoch()/1000.0-7200.0;
    int expired=0;
    while(expired<timestamps_.size() && timestamps_[expired]<cutoff)++expired;
    if(expired>0) {
        timestamps_.remove(0,expired);
        for(auto &series:trends_)series.remove(0,expired);
        graphsDirty_=true;
    }
    if(can_ && can_->connected() && liveDataDirty_ && nowMs-lastSampleMs_>=500) {
        liveDataDirty_=false;
        lastSampleMs_=nowMs;
        appendSample();
    }
    flushFrameRows();
    if(footerValues_.size()==3){
        footerValues_[0]->setText(QStringLiteral("设备 ID: 0x02018100"));
        footerValues_[1]->setText(QStringLiteral("接收帧: ")+QString::number(receiveCount_));
        const qint64 secs=clock_.elapsed()/1000;
        footerValues_[2]->setText(QStringLiteral("运行时间: %1:%2")
            .arg(secs/60,2,10,QChar('0')).arg(secs%60,2,10,QChar('0')));
    }
    if(overviewValues_.size()!=6 || overviewNotes_.size()!=6 || overviewUnits_.size()!=6)return;
    if(!displayDirty_ && !demo_ && !graphsDirty_)return;
    displayDirty_=false;
    const int numCells=24;
    // The BMS FID01 reports the number of fitted temperature probes.
    const int numTemps=probeCount(data_);
    temperatureTitle_->setText(QStringLiteral("温度分布 · %1路").arg(numTemps));
    if(liveTemperatureCount_)liveTemperatureCount_->setText(data_.hasSummary
        ?QStringLiteral("%1 路").arg(numTemps)
        :QStringLiteral("等待 BMS 报文"));
    if(cellBarRemark_ && highVoltage_ && lowVoltage_)
        cellBarRemark_->setText(QStringLiteral("过压 %1V · 欠压 %2V")
            .arg(n(highVoltage_->value()/1000.0,2))
            .arg(n(lowVoltage_->value()/1000.0,2)));
    if(tempBarRemark_ && highTemperature_ && lowTemperature_)
        tempBarRemark_->setText(QStringLiteral("高温 %1°C · 低温 %2°C")
            .arg(n(highTemperature_->value(),0))
            .arg(n(lowTemperature_->value(),0)));
    // FID03 and the cell groups arrive independently. Rank the table's own samples.
    double sum=0,tableMin=0,tableMax=0;
    int count=0;
    for(int i=0;i<numCells;++i)if(data_.hasSummary && i<data_.cellCount && data_.cells[i]>=0) {
        const double voltage=data_.cells[i];
        if(!count || voltage<tableMin) tableMin=voltage;
        if(!count || voltage>tableMax) tableMax=voltage;
        sum+=voltage;
        ++count;
    }
    const bool rankCells=count>0 && count==data_.cellCount && tableMin<tableMax;
    const double avg=count?sum/count:0;
    const bool comparable=count==24 && telemetry_.comparable(nowMs) && data_.hasSummary;
    const double diff=qAbs(sum-data_.packVoltage);
    balance_->setText(QStringLiteral("有效 %1 / %2   ·   总压 %3 V   ·   单体合计 %4 V   ·   偏差 %5   ·   %6")
        .arg(count).arg(data_.hasSummary?QString::number(data_.cellCount):"--")
        .arg(data_.hasSummary?n(data_.packVoltage,1):"--",count==24?n(sum,3):"--",
             comparable?n(diff,3)+" V":"--",!comparable?"等待同步的 24 节数据":
             qRound(diff*1000)<=100?"一致（偏差 ≤ 0.1 V）":"偏差超过 0.1 V，请核对"));
    balance_->setStyleSheet(comparable && qRound(diff*1000)>100?"color:#f5be43":"");

    // Reference pack specification is 24 x 3.2 V; not a BMS-reported nominal voltage.
    const QString nominalText=QStringLiteral("标称 76.8V (24×3.2V) · 均值 %1")
        .arg(count?n(avg,2)+QStringLiteral(" V"):QStringLiteral("--"));
    overviewValues_[0]->setText(data_.hasSummary?n(data_.packVoltage,2):QStringLiteral("--"));
    overviewNotes_[0]->setText(nominalText);
    overviewNotes_[0]->setStyleSheet("color:#b977ff;font-size:11px;");

    // Show the unsigned raw value * 0.1 A; charge/discharge direction comes from the separate state field.
    overviewValues_[1]->setText(data_.hasStatus?n(data_.currentRawAmps,2):QStringLiteral("--"));
    const QString direction=data_.chargeState==1?QStringLiteral("充电中"):
        data_.chargeState==2?QStringLiteral("放电中"):
        data_.chargeState==0?QStringLiteral("空闲"):QStringLiteral("状态未知");
    const bool currentAlarm=data_.hasStatus &&
        ((data_.chargeState==1 && data_.currentRawAmps>chargeOvercurrent_->value()) ||
         (data_.chargeState==2 && data_.currentRawAmps>dischargeOvercurrent_->value()));
    overviewNotes_[1]->setText(data_.hasStatus
        ?direction+QStringLiteral(" · %1 A").arg(n(data_.currentRawAmps,2))
           +(currentAlarm?QStringLiteral(" · 本地过流告警"):QString())
        :QStringLiteral("等待电流/状态报文"));
    overviewNotes_[1]->setStyleSheet(QStringLiteral("color:%1;font-size:11px;")
        .arg(currentAlarm?"#ed645d":data_.chargeState==1?"#53c98c":
             data_.chargeState==2?"#f5be43":"#7a91ad"));

    overviewValues_[2]->setText(data_.hasStatus?n(data_.soc,2):QStringLiteral("--"));
    overviewNotes_[2]->setText(data_.hasStatus
        ?QStringLiteral("SOH %1%").arg(data_.soh)
        :QStringLiteral("SOH --"));
    overviewNotes_[2]->setStyleSheet("color:#b977ff;font-size:11px;");

    overviewValues_[3]->setText(data_.hasStatus?QString::number(data_.soh):QStringLiteral("--"));
    const QString health=!data_.hasStatus?QStringLiteral("--"):
        data_.soh>=95?QStringLiteral("优秀"):
        data_.soh>=85?QStringLiteral("良好"):QStringLiteral("一般");
    overviewNotes_[3]->setText(health);
    overviewNotes_[3]->setStyleSheet("color:#71839c;font-size:11px;");

    // Charge/discharge indication is based on BYTE3 state, not on unsigned current.
    QString state=QStringLiteral("未知");
    QString color=QStringLiteral("#7a91ad");
    if(data_.hasStatus) {
        if(data_.chargeState==0){state=QStringLiteral("空闲");color="#8797ab";}
        else if(data_.chargeState==1){state=QStringLiteral("充电");color="#53c98c";}
        else if(data_.chargeState==2){state=QStringLiteral("放电");color="#f5be43";}
    }
    overviewValues_[4]->setText(QStringLiteral("● ")+state);
    overviewValues_[4]->setStyleSheet(QStringLiteral("font-size:21px;font-weight:700;color:%1;").arg(color));

    // Clearly distinguish BMS-reported faults from local threshold warnings.
    // The levels below originate from FID05, not from UI alarm settings.
    int severe=0;
    for(int level:data_.levels) if(level==3) ++severe;
    overviewNotes_[4]->setText(data_.hasFaultFrame
        ?QStringLiteral("BMS 上报：三级故障 %1 项 / 当前故障 %2 项").arg(severe).arg(data_.faults.size())
        :QStringLiteral("BMS 上报：三级故障 -- / 当前故障 --"));
    overviewNotes_[4]->setStyleSheet("color:#71839c;font-size:11px;");

    overviewValues_[5]->setText(data_.hasCellExtremes
        ?n((data_.maxCellVoltage-data_.minCellVoltage)*1000,2)
        :QStringLiteral("--"));
    const double deltaMv=data_.hasCellExtremes
        ?qRound((data_.maxCellVoltage-data_.minCellVoltage)*1000.0):0.0;
    const bool deltaAlarm=data_.hasCellExtremes && deltaMv>deltaVoltage_->value();
    const QString deltaThreshold=QString::number(deltaVoltage_->value(),'f',0);
    overviewNotes_[5]->setText(data_.hasCellExtremes
        ?QStringLiteral("%1 V (最高) - %2 V (最低) · 阈值 %3mV")
            .arg(n(data_.maxCellVoltage,3)).arg(n(data_.minCellVoltage,3))
            .arg(deltaThreshold)
          +(deltaAlarm?QStringLiteral(" · 本地压差告警"):QString())
        :QStringLiteral("最高 -- / 最低 -- · 阈值 %1mV").arg(deltaThreshold));
    overviewNotes_[5]->setStyleSheet(
        deltaAlarm?"color:#ed645d;font-size:11px;":"color:#b977ff;font-size:11px;");
    const bool cellExt=data_.hasCellExtremes;
    cellValues_[0]->setText(cellExt?n(data_.maxCellVoltage,2)+" V":"--");
    cellValues_[1]->setText(cellExt?n(data_.minCellVoltage,2)+" V":"--");
    cellValues_[2]->setText(count?n(avg,2)+" V":"--");
    cellValues_[3]->setText(cellExt?n(deltaMv,2)+" mV":"--");
    cellNotes_[0]->setText(cellExt?QString("#%1").arg(data_.maxCellIndex):"--");
    cellNotes_[1]->setText(cellExt?QString("#%1").arg(data_.minCellIndex):"--");
    constexpr double nominalCellV=3.20;
    const int deviation=qRound((avg-nominalCellV)*100);
    const QString signedOffset=(deviation>0?QStringLiteral("+"):QString())+n(deviation/100.0,2);
    cellNotes_[2]->setText(count?QStringLiteral("%1 串均值 · 标称 %2V · %3V 偏差")
        .arg(count).arg(n(nominalCellV,2),signedOffset):QStringLiteral("--"));
    const QString deltaState=!cellExt?QStringLiteral("等待数据"):
        deltaAlarm?QStringLiteral("需均衡"):QStringLiteral("阈值内");
    cellNotes_[3]->setText(QStringLiteral("阈值 %1mV · %2").arg(deltaThreshold,deltaState));
    highlightMetric(cellValues_[3],deltaAlarm);
    if(cellTable_&&cellTable_->rowCount()!=numCells)cellTable_->setRowCount(numCells);
    for(int i=0;i<numCells;++i){
        double v=data_.cells[i];bool valid=data_.hasSummary && i<data_.cellCount && v>=0;
        bool alarm=valid&&(v*1000>highVoltage_->value()||v*1000<lowVoltage_->value());
        const bool lowest=valid && rankCells && v==tableMin;
        const bool highest=valid && rankCells && v==tableMax;
        QStringList notes;
        if(!valid) notes<<"未收到或已超时";
        if(lowest) notes<<"最低电压";
        if(highest) notes<<"最高电压";
        if(alarm) notes<<"本地阈值告警";
        const bool associated=lowest && data_.hasFaultFrame && data_.levels[cellUnderVoltage]>0;
        if(associated) notes<<"BMS 报单体欠压（未指定故障位置）";
        if(valid && !data_.hasFaultFrame) notes<<"BMS 故障状态未知";
        if(notes.isEmpty()) notes<<"本地阈值内";
        alarm|=associated;
        QStringList row={QString("#%1").arg(i+1,3,10,QChar('0')),
            valid?n(v,3):QStringLiteral("--"),
            valid&&count?n((v-avg)*1000,1):QStringLiteral("--"),
            notes.join(" · ")};
        for(int j=0;j<row.size();++j){
            auto *item=cellTable_->item(i,j);if(!item){item=new QTableWidgetItem;cellTable_->setItem(i,j,item);}
            if(item->text()!=row[j]) {
                item->setText(row[j]);
                item->setToolTip(row[j]);
            }
            const QColor color=alarm?red:QColor("#c5d8ed");
            if(item->foreground().color()!=color) item->setForeground(color);
        }
    }
    double tempSum=0;
    int tempSamples=0;
    for(int i=0;data_.hasSummary && i<numTemps;++i) {
        if(data_.temperatures[i]==-999) continue;
        tempSum+=data_.temperatures[i];
        ++tempSamples;
    }
    const double tempAvg=tempSamples?tempSum/tempSamples:0;
    const bool tempExt=data_.hasTempExtremes;
    const bool hot=tempExt && data_.maxTemperature>highTemperature_->value();
    const bool cold=tempExt && data_.minTemperature<lowTemperature_->value();
    temperatureValues_[0]->setText(tempExt?QString::number(data_.maxTemperature)+" °C":"--");
    temperatureValues_[1]->setText(tempExt?QString::number(data_.minTemperature)+" °C":"--");
    temperatureValues_[2]->setText(tempSamples?n(tempAvg,1)+" °C":"--");
    temperatureValues_[3]->setText(tempExt?QString::number(data_.maxTemperature-data_.minTemperature)+" °C":"--");
    temperatureNotes_[0]->setText(tempExt?QString("#%1").arg(data_.maxTempIndex)
        +(hot?QStringLiteral(" · 高温告警"):QString()):QStringLiteral("--"));
    temperatureNotes_[1]->setText(tempExt?QString("#%1").arg(data_.minTempIndex)
        +(cold?QStringLiteral(" · 低温告警"):QString()):QStringLiteral("--"));
    temperatureNotes_[2]->setText(data_.hasSummary?QStringLiteral("有效温感 %1 / %2 路")
        .arg(tempSamples).arg(numTemps):QStringLiteral("等待数据"));
    temperatureNotes_[3]->setText(tempExt?QStringLiteral("最高 %1°C − 最低 %2°C")
        .arg(data_.maxTemperature).arg(data_.minTemperature):QStringLiteral("--"));
    highlightMetric(temperatureValues_[0],hot);
    highlightMetric(temperatureValues_[1],cold);
    if(temperatureTable_&&temperatureTable_->rowCount()!=numTemps)temperatureTable_->setRowCount(numTemps);
    for(int i=0;i<numTemps;++i) {
        int t=data_.temperatures[i];bool valid=data_.hasSummary && i<data_.temperatureCount && t!=-999;
        bool alarm=valid&&(t>highTemperature_->value()||t<lowTemperature_->value());
        QStringList row={QString("#%1").arg(i+1,2,10,QChar('0')),
            valid?QString::number(t):QStringLiteral("--"),
            valid?n(t-tempAvg,1):QStringLiteral("--"),
            !valid?QStringLiteral("未收到或已超时"):alarm?QStringLiteral("本地阈值告警"):QStringLiteral("正常")};
        for(int j=0;j<row.size();++j) {
            auto *item=temperatureTable_->item(i,j);
            if(!item){item=new QTableWidgetItem;temperatureTable_->setItem(i,j,item);}
            item->setText(row[j]);item->setToolTip(row[j]);item->setForeground(alarm?red:QColor("#c5d8ed"));
        }
    }
    updateFaults();updateGraphs();
}
void DashboardWindow::exportTable(QTableWidget *source,const QString &name) {
    const QString path=QFileDialog::getSaveFileName(this,QStringLiteral("导出 CSV"),name,QStringLiteral("CSV (*.csv)"));
    if(path.isEmpty())return;
    if(!recordingPath_.isEmpty() && QFileInfo(path)==QFileInfo(recordingPath_)) {
        QMessageBox::warning(this,"导出失败","请另选文件名，保留完整录制文件。");return;
    }
    QFile f(path);
    if(!f.open(QIODevice::WriteOnly|QIODevice::Text)){
        QMessageBox::warning(this,QStringLiteral("导出失败"),f.errorString());return;
    }
    QTextStream out(&f);
    out.setEncoding(QStringConverter::Utf8);
    auto cell=[](QString s){s.replace("\"","\"\"");return QStringLiteral("\"")+s+QStringLiteral("\"");};
    for(int c=0;c<source->columnCount();++c){if(c)out<<',';out<<cell(source->horizontalHeaderItem(c)->text());}
    out<<'\n';
    for(int r=0;r<source->rowCount();++r){
        for(int c=0;c<source->columnCount();++c) {
            if(c)out<<',';
            auto *item=source->item(r,c);
            out<<cell(item?item->text():QString{});
        }
        out<<'\n';
    }
}
void DashboardWindow::stopRecording() {
    if(!recording_)return;
    recording_=false;
    recordingDuration_=clock_.elapsed()-recordingStart_;
    writer_.finish();
    recordButton_->setEnabled(true);
    stopRecordButton_->setEnabled(false);
    recordState_->setText(writer_.error().isEmpty()?"● 已停止":"● 写入失败，文件可能不完整");
    if(!writer_.error().isEmpty()) {
        recordDetail_->setText(writer_.error()+" · "+recordingPath_);
        QMessageBox::warning(this,"录制失败",writer_.error()+"，请检查文件。");
    }
}
void DashboardWindow::refreshRecording() {
    if(recording_ && !writer_.error().isEmpty()) stopRecording();
    if(recordingValues_.size()!=4)return;
    const auto seconds=(recording_?clock_.elapsed()-recordingStart_:recordingDuration_)/1000;
    recordingValues_[0]->setText(QString("%1:%2:%3").arg(seconds/3600,2,10,QChar('0'))
        .arg(seconds/60%60,2,10,QChar('0')).arg(seconds%60,2,10,QChar('0')));
    recordingValues_[1]->setText(QString::number(recordedCount_)+" 帧");
    recordingValues_[2]->setText(n(writer_.bytes()/1024.,1)+" KB");
    recordingValues_[3]->setText(QString::number(captured_.size())+" 帧");
}
void DashboardWindow::exportFrames() {
    if(captured_.isEmpty()) {
        QMessageBox::information(this,"没有数据","请先录制 CAN 报文。");return;
    }
    const auto path=QFileDialog::getSaveFileName(this,"导出最近缓冲","bms_recent.csv","CSV (*.csv)");
    if(path.isEmpty())return;
    if(!recordingPath_.isEmpty() && QFileInfo(path)==QFileInfo(recordingPath_)) {
        QMessageBox::warning(this,"导出失败","请另选文件名，保留完整录制文件。");return;
    }
    QSaveFile file(path);
    if(!file.open(QIODevice::WriteOnly)) {
        QMessageBox::warning(this,"导出失败",file.errorString());return;
    }
    file.write(csvLine(logColumns));
    for(const auto &row:captured_) file.write(csvLine(row));
    if(!file.commit()) QMessageBox::warning(this,"导出失败",file.errorString());
}
