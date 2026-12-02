#pragma once

class MainWindow;
class QString;

class MainWindowDialogs {
public:
    explicit MainWindowDialogs(MainWindow& mainWindow);

    void showDetails(int tab);
    void addRecordForTab(int tab);
    void editRecordForTab(int tab);
    void onAccountAction(int mode);
    void addServiceToOrder(int orderId);
    void removeServiceFromOrder(int orderId);
    void addPartToOrder(int orderId);
    void removePartFromOrder(int orderId);

private:
    QString detailsHtml(int tab, int id) const;
    void createAccountDialog();
    void removeAccountDialog();
    void changePasswordDialog();

    MainWindow& mainWindow;
};
