#include "gui/web_page_tab.h"

#include "gui/text.h"

#include <QBoxLayout>
#include <QCheckBox>
#include <QComboBox>
#include <QEvent>
#include <QLabel>
#include <QNetworkInterface>
#include <QSettings>
#include <QSpinBox>
#include <QStyle>

namespace ds {

namespace {

/// Addresses that a phone in the same network can use.
QStringList networkAddresses() {
    QStringList result;
    for (const QNetworkInterface& card : QNetworkInterface::allInterfaces()) {
        const auto flags = card.flags();
        if (!flags.testFlag(QNetworkInterface::IsRunning) ||
            flags.testFlag(QNetworkInterface::IsLoopBack)) {
            continue;
        }
        for (const QNetworkAddressEntry& entry : card.addressEntries()) {
            const QHostAddress address = entry.ip();
            if (address.protocol() == QAbstractSocket::IPv4Protocol && !address.isLinkLocal()) {
                result += address.toString();
            }
        }
    }
    return result;
}

} // namespace

WebPageTab::WebPageTab(std::shared_ptr<const CurrentStore> current, QSettings& settings,
                       QWidget* parent)
    : QWidget(parent), m_server(std::move(current)), m_settings(settings), m_on(new QCheckBox),
      m_scope(new QComboBox), m_portLabel(new QLabel), m_port(new QSpinBox), m_state(new QLabel),
      m_address(new QLabel), m_warning(new QLabel) {
    m_scope->addItem(QString(), false);
    m_scope->addItem(QString(), true);
    m_scope->setSizeAdjustPolicy(QComboBox::AdjustToContents);
    m_port->setRange(1024, 65535);
    m_port->setButtonSymbols(QAbstractSpinBox::NoButtons);
    m_port->setValue(m_settings.value(QStringLiteral("web/port"), 8080).toInt());
    m_address->setTextFormat(Qt::RichText);
    m_address->setOpenExternalLinks(true);
    m_address->setTextInteractionFlags(Qt::TextBrowserInteraction);
    m_address->setWordWrap(true);
    m_state->setTextFormat(Qt::PlainText);
    m_warning->setWordWrap(true);
    m_warning->setProperty("muted", true);

    auto* const row = new QHBoxLayout;
    row->addWidget(m_on);
    row->addWidget(m_scope);
    row->addWidget(m_portLabel);
    row->addWidget(m_port);
    row->addSpacing(12);
    row->addWidget(m_state);
    row->addStretch(1);
    auto* const layout = new QVBoxLayout(this);
    layout->setContentsMargins(8, 8, 8, 8);
    layout->addLayout(row);
    layout->addWidget(m_address);
    layout->addWidget(m_warning);
    layout->addStretch(1);

    connect(m_on, &QCheckBox::toggled, this, &WebPageTab::restart);
    connect(m_scope, &QComboBox::activated, this, [this] {
        // Opening to the network is a choice of its own; it never happens to a running server.
        m_on->setChecked(false);
        showState();
    });
    connect(m_port, &QSpinBox::editingFinished, this, [this] {
        if (m_server.running() && m_server.port() != m_port->value()) {
            restart();
        }
    });
    setTexts();
}

void WebPageTab::setTexts() {
    m_on->setText(tr("Show the values in a browser"));
    m_scope->setAccessibleName(tr("Who can open the page"));
    m_scope->setItemText(0, tr("only on this computer"));
    m_scope->setItemText(1, tr("in the local network, with a code"));
    m_portLabel->setText(tr("Port"));
    m_portLabel->setBuddy(m_port);
    showState();
}

void WebPageTab::changeEvent(QEvent* event) {
    if (event->type() == QEvent::LanguageChange) {
        setTexts();
    }
    QWidget::changeEvent(event);
}

void WebPageTab::restart() {
    m_error = {};
    m_server.stop();
    if (m_on->isChecked()) {
        const bool network = m_scope->currentData().toBool();
        m_code = network ? WebServer::makeAccessCode() : std::string();
        m_error = m_server.start(
            {.port = m_port->value(), .localNetwork = network, .accessCode = m_code});
        if (m_error.empty()) {
            m_settings.setValue(QStringLiteral("web/port"), m_port->value());
        } else {
            const QSignalBlocker blocker(m_on);
            m_on->setChecked(false);
        }
    }
    showState();
}

void WebPageTab::startLocal(int port) {
    m_scope->setCurrentIndex(0);
    m_port->setValue(port);
    m_on->setChecked(true);
}

void WebPageTab::refresh() {
    showState();
}

void WebPageTab::showState() {
    const bool failed = !m_error.empty();
    QString state;
    if (failed) {
        state = translated(m_error);
    } else if (m_server.running()) {
        state = tr("Viewers: %1 of %2").arg(m_server.viewers()).arg(WebServer::kMostViewers);
    }
    m_state->setText(state);
    if (m_state->property("error").toBool() != failed) {
        m_state->setProperty("error", failed);
        m_state->style()->polish(m_state);
    }

    const bool network = m_scope->currentData().toBool();
    QString address;
    if (m_server.running()) {
        QStringList hosts = network ? networkAddresses() : QStringList();
        if (hosts.isEmpty()) {
            hosts += QStringLiteral("127.0.0.1");
        }
        QStringList links;
        for (const QString& host : hosts) {
            links += QStringLiteral("<a href=\"http://%1:%2/\">http://%1:%2/</a>")
                         .arg(host)
                         .arg(m_server.port());
        }
        address = tr("Address: %1").arg(links.join(QStringLiteral(" &nbsp; ")));
        if (network) {
            address += QStringLiteral("<br>") +
                       tr("Access code: %1")
                           .arg(QStringLiteral("<b>") + QString::fromStdString(m_code) +
                                QStringLiteral("</b>"));
        }
    }
    if (m_address->text() != address) {
        m_address->setText(address);
    }
    m_address->setVisible(!address.isEmpty());
    m_warning->setText(
        network ? tr("Everybody in your network who has the code can see the values. The "
                     "connection is not encrypted, so do this only in a network you trust. The "
                     "page cannot send commands. If a phone does not open the page, a firewall "
                     "may block the program: Windows asks about it at the first start, and the "
                     "answer can need an administrator.")
                : tr("A light page with the current values and a graph. Other devices cannot open "
                     "it, and it cannot send commands."));
}

} // namespace ds
