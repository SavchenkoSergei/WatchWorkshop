#include <QApplication>
#include <QFileInfo>
#include <QCoreApplication>
#include <QStringList>
#include <QMessageBox>
#include <QSettings>

#include "Exceptions.h"
#include "LoginDialog.h"
#include "MainWindow.h"
#include "Style.h"
#include "Workshop.h"

int main(int argc, char* argv[]) {
    QApplication app(argc, argv);
    QApplication::setStyle("Fusion");
    applyTheme(QSettings("WatchWorkshop", "WatchWorkshop").value("darkTheme", false).toBool());

    const QString dataDirectory = QCoreApplication::applicationDirPath() + "/data";
    const QStringList requiredDataFiles{ "parts.txt", "services.txt" };
    for (const QString& fileName : requiredDataFiles) {
        const QString filePath = dataDirectory + "/" + fileName;
        if (!QFileInfo::exists(filePath)) {
            QMessageBox::critical(nullptr, "Файлы данных",
                "Не найден файл данных:\n" + filePath +
                "\n\nПроверьте, что папка data находится рядом с исполняемым файлом.");
            return 1;
        }
    }

    Workshop workshop(dataDirectory.toStdString());
    try {
        workshop.loadAll();
    }
    catch (const WorkshopException& e) {
        QMessageBox::warning(nullptr, "Загрузка данных",
            QString::fromUtf8(e.what()) + "\nФайлы данных переименованы в *.bak. Программа продолжит работу с пустыми данными.");
    }
    workshop.accountManager().ensureDefaultAccount();

    LoginDialog login;
    while (login.exec() == QDialog::Accepted) {
        Role role = Role::Guest;
        int accountId = 0;
        int masterId = 0;
        QString name = "Гость";
        if (!login.isGuest()) {
            try {
                Account account = workshop.accountManager().login(login.getLogin().toStdString(), login.getPassword().toStdString());
                role = account.getRole();
                accountId = account.getId();
                masterId = account.getMasterId();
                name = login.getLogin();
            }
            catch (const WorkshopException& e) {
                QMessageBox::warning(nullptr, "Вход", QString::fromUtf8(e.what()));
                continue;
            }
        }

        workshop.setActor(role == Role::Guest ? "гость" : name.toStdString(), role, masterId);
        MainWindow window(&workshop, role, accountId, name, masterId);
        window.show();
        QApplication::exec();
        if (!window.wantsRelogin()) break;
    }
    return 0;
}
