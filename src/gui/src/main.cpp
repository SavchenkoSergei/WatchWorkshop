#include <QApplication>
#include <QCoreApplication>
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
    Workshop workshop(dataDirectory.toStdString());
    try {
        workshop.persistence().loadAll(workshop);
    }
    catch (const WorkshopException& e) {
        workshop.recordAuditEvent("система", Role::Guest, "Ошибка загрузки", e.what());
        QMessageBox::critical(nullptr, "Не удалось загрузить данные",
            QString::fromUtf8(e.what()) +
            "\n\nФайлы не переименовывались и не удалялись. Проверьте содержимое папки data и резервные файлы .bak.");
        return 1;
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
