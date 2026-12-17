#include "OrderDialog.h"

#include <QComboBox>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QLabel>
#include <QMessageBox>
#include <QSpinBox>
#include <QDate>
#include <QLocale>

#include "Dates.h"
#include "Exceptions.h"
#include "Workshop.h"

OrderDialog::OrderDialog(const Choices& clients, const Choices& watches, const Choices& masters,
    bool serviceOnly, QWidget* parent, int preselectedClientId,
    int preselectedWatchId, const Workshop* workshopContext)
    : QDialog(parent), allWatches(watches), serviceOnly(serviceOnly), workshopContext(workshopContext) {
    setWindowTitle(serviceOnly ? "Добавление услуги" : "Новый заказ");
    setMinimumWidth(460);
    form = new QFormLayout(this);

    serviceBox = new QComboBox(this);
    brandLabel = new QLabel(this);
    priceLabel = new QLabel(this);
    complexitySpin = new QSpinBox(this);
    complexitySpin->setRange(1, 5);
    disassemblySpin = new QSpinBox(this);
    disassemblySpin->setRange(1, 3);
    complicationSpin = new QSpinBox(this);
    complicationSpin->setRange(1, 10);
    laborHoursLabel = new QLabel("—", this);
    laborHoursLabel->setToolTip(
        "Рассчитывается автоматически: базовое время услуги увеличивается на 20% "
        "за каждый уровень сложности выше первого и на 0,25 ч за каждую дополнительную "
        "ступень разборки или функцию сверх первой.");
    previewLabel = new QLabel(this);
    previewLabel->setStyleSheet("font-weight: bold;");

    if (!serviceOnly) {
        clientBox = new QComboBox(this);
        for (const Choice& c : clients) clientBox->addItem(c.title, c.id);
        watchBox = new QComboBox(this);
        masterBox = new QComboBox(this);
        masterBox->addItem("— не назначен —", 0);
        for (const Choice& m : masters) masterBox->addItem(m.title, m.id);
        form->addRow("Клиент:", clientBox);
        form->addRow("Часы:", watchBox);
        form->addRow("Мастер:", masterBox);
        connect(masterBox, qOverload<int>(&QComboBox::currentIndexChanged), this,
            [this] { updatePreview(); });
    }
    form->addRow("Услуга:", serviceBox);
    form->addRow("Класс марки:", brandLabel);
    form->addRow("Цена работы, BYN:", priceLabel);
    form->addRow("Сложность (1–5):", complexitySpin);
    form->addRow("Уровень разборки (1–3):", disassemblySpin);
    form->addRow("Доп. функции (календарь, фаза луны и т. п.):", complicationSpin);
    form->addRow("Расчётное время работы мастера:", laborHoursLabel);
    form->addRow("Цена, срок и трудозатраты:", previewLabel);

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    form->addRow(buttons);
    connect(buttons, &QDialogButtonBox::accepted, this, &OrderDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &OrderDialog::reject);

    connect(serviceBox, qOverload<int>(&QComboBox::currentIndexChanged), this,
        [this] { updateServiceFields(); });
    connect(complexitySpin, qOverload<int>(&QSpinBox::valueChanged), this, [this] { updatePreview(); });
    connect(disassemblySpin, qOverload<int>(&QSpinBox::valueChanged), this, [this] { updatePreview(); });
    connect(complicationSpin, qOverload<int>(&QSpinBox::valueChanged), this, [this] { updatePreview(); });

    if (!serviceOnly) {
        connect(clientBox, qOverload<int>(&QComboBox::currentIndexChanged), this,
            [this] { refillWatches(); });
        connect(watchBox, qOverload<int>(&QComboBox::currentIndexChanged), this,
            [this] { refillServices(); });
        if (preselectedClientId != 0) {
            if (int index = clientBox->findData(preselectedClientId); index >= 0) {
                clientBox->setCurrentIndex(index);
            }
        }
        refillWatches();
        if (preselectedWatchId != 0) {
            if (int index = watchBox->findData(preselectedWatchId); index >= 0) {
                watchBox->setCurrentIndex(index);
            }
        }
    }
    refillServices();
}

const Choice* OrderDialog::currentWatch() const {
    if (serviceOnly) return allWatches.isEmpty() ? nullptr : &allWatches.first();
    int id = watchBox->currentData().toInt();
    for (const Choice& w : allWatches)
        if (w.id == id) return &w;
    return nullptr;
}

const ServiceTemplate* OrderDialog::currentTemplate() const {
    int index = serviceBox->currentData().toInt();
    if (serviceBox->count() == 0 || index < 0 || index >= static_cast<int>(offered.size())) return nullptr;
    return offered[static_cast<std::size_t>(index)];
}

void OrderDialog::refillWatches() {
    watchBox->blockSignals(true);
    watchBox->clear();
    int owner = clientBox->currentData().toInt();
    for (const Choice& w : allWatches)
        if (w.parentId == owner) watchBox->addItem(w.title, w.id);
    watchBox->blockSignals(false);
    refillServices();
}

void OrderDialog::refillServices() {
    serviceBox->blockSignals(true);
    serviceBox->clear();
    offered.clear();
    if (const Choice* watch = currentWatch())
        offered = ServiceCatalog::forMechanism(watch->mechanism.toStdString());
    for (std::size_t i = 0; i < offered.size(); ++i)
        serviceBox->addItem(QString::fromStdString(offered[i]->name), static_cast<int>(i));
    serviceBox->blockSignals(false);
    updateServiceFields();
}

void OrderDialog::updateServiceFields() {
    const ServiceTemplate* t = currentTemplate();
    ServiceExtra extra = t ? t->extra : ServiceExtra::None;
    auto show = [this](QWidget* field, bool visible) {
        form->labelForField(field)->setVisible(visible);
        field->setVisible(visible);
        };
    show(disassemblySpin, extra == ServiceExtra::Disassembly);
    show(complicationSpin, extra == ServiceExtra::Complications);

    BrandInfo brand{ "обычная", 1.0 };
    if (const Choice* watch = currentWatch()) brand = ServiceCatalog::brandInfo(watch->brand.toStdString());
    brandLabel->setText(QString::fromStdString(brand.title) + " (×" + QString::number(brand.factor, 'f', 2) + ")");
    priceLabel->setText(t ? QString::number(t->basePrice * brand.factor, 'f', 2) +
        "  (каталог услуг × класс марки)" : QString("—"));
    updatePreview();
}

void OrderDialog::updatePreview() {
    try {
        const std::shared_ptr<Service> service = getService();
        const double laborHours = service->getEstimatedLaborHours();
        laborHoursLabel->setText(QString::number(laborHours, 'f', 2) + " ч");

        QString scheduleText;
        if (serviceOnly) {
            scheduleText = service->minimumTechnologyDays() > 0
                ? QString("технологический минимум %1 раб. дн.").arg(service->minimumTechnologyDays())
                : QStringLiteral("без обязательной технологической выдержки");
        } else {
            const int masterId = masterBox ? masterBox->currentData().toInt() : 0;
            if (masterId == 0) {
                scheduleText = QStringLiteral("прогноз появится после назначения мастера");
            } else if (workshopContext) {
                const std::string today = dates::today();
                const std::string projected = workshopContext->previewPlannedDate(masterId, today,
                    laborHours, service->minimumTechnologyDays(), today);
                const QDate date = QDate::fromString(QString::fromStdString(projected), Qt::ISODate);
                scheduleText = date.isValid()
                    ? QString("прогноз готовности %1").arg(QLocale(QLocale::Russian).toString(date, "d MMMM yyyy"))
                    : QStringLiteral("прогноз срока недоступен");
            } else {
                scheduleText = service->minimumTechnologyDays() > 0
                    ? QString("технологический минимум %1 раб. дн.").arg(service->minimumTechnologyDays())
                    : QStringLiteral("прогноз доступен после назначения мастера");
            }
        }

        previewLabel->setText(QString("%1 BYN · %2 · работа %3 ч")
            .arg(service->calculateCost(), 0, 'f', 2)
            .arg(scheduleText)
            .arg(laborHours, 0, 'f', 2));
    }
    catch (const WorkshopException& e) {
        laborHoursLabel->setText("—");
        previewLabel->setText(QString::fromUtf8(e.what()));
    }
}

void OrderDialog::validate() const {
    if (!serviceOnly) {
        if (clientBox->count() == 0) throw InvalidInputException("Клиент (сначала добавьте клиента)");
        if (watchBox->count() == 0) throw InvalidInputException("Часы (у клиента нет принятых часов)");
    }
    if (!currentTemplate())
        throw InvalidInputException("Услуга (для этого типа механизма нет услуг в прайс-листе)");
}

void OrderDialog::accept() {
    try {
        validate();
        getService();
        QDialog::accept();
    }
    catch (const InvalidInputException& e) {
        QMessageBox::warning(this, "Ошибка ввода", QString::fromUtf8(e.what()));
    }
}

int OrderDialog::getClientId() const { return clientBox ? clientBox->currentData().toInt() : 0; }
int OrderDialog::getWatchId() const {
    if (serviceOnly) return allWatches.isEmpty() ? 0 : allWatches.first().id;
    return watchBox->currentData().toInt();
}
int OrderDialog::getMasterId() const { return masterBox ? masterBox->currentData().toInt() : 0; }

std::shared_ptr<Service> OrderDialog::getService() const {
    const ServiceTemplate* t = currentTemplate();
    if (!t) throw InvalidInputException("Услуга");
    BrandInfo brand{ "обычная", 1.0 };
    if (const Choice* watch = currentWatch()) brand = ServiceCatalog::brandInfo(watch->brand.toStdString());
    int extraValue = 0;
    switch (t->extra) {
        using enum ServiceExtra;
    case Disassembly:   extraValue = disassemblySpin->value(); break;
    case Complications: extraValue = complicationSpin->value(); break;
    case None:          break;
    }
    return ServiceCatalog::create(*t, complexitySpin->value(), extraValue, brand.factor);
}
