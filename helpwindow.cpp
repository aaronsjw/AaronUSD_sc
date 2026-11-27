#include "helpwindow.h"
#include "ui_helpwindow.h"

HelpWindow::HelpWindow(QWidget *parent) :
    QDialog(parent),
    ui(new Ui::HelpWindow)
{
    ui->setupUi(this);
    setModal(true);
    setWindowTitle("How to use this application");
}

HelpWindow::~HelpWindow()
{
    delete ui;
}
