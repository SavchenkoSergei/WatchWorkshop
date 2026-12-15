#include "PartDialog.h"

#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QLineEdit>
#include <QLabel>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QSpinBox>
#include <QStringList>

#include "Exceptions.h"
#include "Validation.h"

PartDialog::PartDialog(QWidget* parent, const Part* existing) : QDialog(parent) {
    setWindowTitle(existing ? "Редактирование детали" : "Новая деталь");
    setMinimumWidth(470);
    nameEdit = new QLineEdit(this);
    categoryEdit = new QLineEdit(this);
    originalForEdit = new QPlainTextEdit(this);
    originalForEdit->setPlaceholderText("Rolex|Submariner\nOmega|Seamaster");
    originalForEdit->setMaximumHeight(80);
    fitmentsEdit = new QPlainTextEdit(this);
    fitmentsEdit->setPlaceholderText("Rolex|Submariner\nOmega|Seamaster\nTissot|PRX");
    fitmentsEdit->setMinimumHeight(105);
    qtySpin = new QSpinBox(this);
    qtySpin->setRange(0, 100000);
    priceSpin = new QDoubleSpinBox(this);
    priceSpin->setRange(0, 100000);
    priceSpin->setDecimals(2);

    if (existing) {
        nameEdit->setText(QString::fromStdString(existing->getName()));
        categoryEdit->setText(QString::fromStdString(existing->getCategory()));
        QStringList originalLines;
        for (const PartFitment& fitment : existing->getOriginalFor())
            originalLines << QString::fromStdString(fitment.brand + "|" + fitment.model);
        originalForEdit->setPlainText(originalLines.join("\n"));
        QStringList fitmentLines;
        for (const PartFitment& fitment : existing->getFitments())
            fitmentLines << QString::fromStdString(fitment.brand + "|" + fitment.model);
        fitmentsEdit->setPlainText(fitmentLines.join("\n"));
        qtySpin->setValue(existing->getQuantity());
        priceSpin->setValue(existing->getPrice());
    }

    auto* form = new QFormLayout(this);
    form->addRow("Наименование:", nameEdit);
    form->addRow("Категория:", categoryEdit);
    form->addRow("Оригинал для (марка|модель, одна пара на строку):", originalForEdit);
    form->addRow("Совместима с (марка|модель, одна пара на строку):", fitmentsEdit);
    auto* explanation = new QLabel(
        "Оригинальность задаётся отдельно для каждой модели. Все указанные совместимые модели, "
        "которых нет в списке «Оригинал для», автоматически считаются аналогами. "
        "Оригинальные модели автоматически также считаются совместимыми. "
        "Если применимость пока не указана, позиция останется на складе, но не будет предлагаться для заказа.", this);
    explanation->setWordWrap(true);
    form->addRow(explanation);
    form->addRow("Количество:", qtySpin);
    form->addRow("Цена, BYN:", priceSpin);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    form->addRow(buttons);
    connect(buttons, &QDialogButtonBox::accepted, this, &PartDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &PartDialog::reject);
}

void PartDialog::validate() const {
    if (!validation::isValidText(nameEdit->text().trimmed().toStdString()))
        throw InvalidInputException("Наименование (не пусто, до 80 символов)");

    const auto validateFitments = [](const QStringList& lines, const char* field, bool required) {
        if (required && lines.isEmpty()) throw InvalidInputException(field);
        for (const QString& line : lines) {
            const QStringList fields = line.split('|');
            if (fields.size() != 2) throw InvalidInputException("Формат применимости: Марка|Модель");
            const std::string brand = fields[0].trimmed().toStdString();
            const std::string model = fields[1].trimmed().toStdString();
            if (brand.empty() && model.empty())
                throw InvalidInputException("Строка применимости должна содержать марку и/или модель");
            if (!brand.empty() && !validation::isValidText(brand))
                throw InvalidInputException("Марка часов");
            if (!model.empty() && !validation::isValidText(model))
                throw InvalidInputException("Модель часов");
        }
    };

    const QStringList originalLines = originalForEdit->toPlainText().split('\n', Qt::SkipEmptyParts);
    const QStringList compatibleLines = fitmentsEdit->toPlainText().split('\n', Qt::SkipEmptyParts);
    validateFitments(originalLines, "Список моделей, для которых деталь оригинальная", false);
    validateFitments(compatibleLines, "Список совместимых моделей", false);
}

void PartDialog::accept() {
    try {
        validate();
        QDialog::accept();
    } catch (const InvalidInputException& e) {
        QMessageBox::warning(this, "Ошибка ввода", QString::fromUtf8(e.what()));
    }
}

Part PartDialog::getPart() const {
    const auto parseFitments = [](const QStringList& lines) {
        std::vector<PartFitment> fitments;
        for (const QString& line : lines) {
            const QStringList fields = line.split('|');
            if (fields.size() != 2) continue;
            fitments.emplace_back(PartFitment{ fields[0].trimmed().toStdString(), fields[1].trimmed().toStdString() });
        }
        return fitments;
    };
    const auto originals = parseFitments(originalForEdit->toPlainText().split('\n', Qt::SkipEmptyParts));
    const auto compatible = parseFitments(fitmentsEdit->toPlainText().split('\n', Qt::SkipEmptyParts));
    return Part(0, nameEdit->text().trimmed().toStdString(), categoryEdit->text().trimmed().toStdString(),
        qtySpin->value(), priceSpin->value(), originals, compatible);
}
