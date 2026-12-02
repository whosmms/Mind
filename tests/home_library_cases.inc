void TstUi::homeRecentSearchAndDuplicateNames()
{
    QTemporaryDir files;
    QVERIFY(files.isValid());
    const auto first = files.filePath(QStringLiteral("历史/第一周/课程笔记.lingya"));
    const auto second = files.filePath(QStringLiteral("物理/第一周/课程笔记.lingya"));
    const auto other = files.filePath(QStringLiteral("学习计划.lingya"));
    HomePage home;
    home.resize(800, 640);
    home.setRecentFiles({first, second, other}, {first}, [](const QString &) { return QIcon{}; });
    home.show();
    auto *search = home.findChild<QLineEdit *>("homeRecentSearch");
    auto *list = home.findChild<QListWidget *>("homeRecentFiles");
    auto *empty = home.findChild<QLabel *>("homeRecentEmpty");
    auto *gallery = home.findChild<QPushButton *>("homeTemplateLibrary");
    auto *currentTitle = home.findChild<QLabel *>("homeCurrentProject");
    auto *resume = home.findChild<QPushButton *>("homeContinue");
    QVERIFY(search && list && empty && gallery && currentTitle && resume);
    QCOMPARE(currentTitle->text(), QStringLiteral("未命名导图"));
    home.setCurrentTitle(QStringLiteral("<下周课程>"));
    QCOMPARE(currentTitle->textFormat(), Qt::PlainText);
    QCOMPARE(currentTitle->text(), QStringLiteral("<下周课程>"));
    QCOMPARE(currentTitle->parentWidget(), resume->parentWidget());
    QTRY_VERIFY(list->isVisible() && search->isVisible());
    QVERIFY(list->mapTo(&home, QPoint()).y() < gallery->mapTo(&home, QPoint()).y());
    QVERIFY(list->item(0)->text().startsWith(QStringLiteral("置顶")));
    QVERIFY(
        list->item(0)->text().contains(QDir::toNativeSeparators(QStringLiteral("历史/第一周"))));
    QVERIFY(
        list->item(1)->text().contains(QDir::toNativeSeparators(QStringLiteral("物理/第一周"))));
    QVERIFY(!list->item(2)->text().contains(files.path()));

    QSignalSpy opens(&home, &HomePage::recentRequested);
    search->setText(QStringLiteral("物理 课"));
    QVERIFY(list->item(0)->isHidden());
    QVERIFY(!list->item(1)->isHidden());
    QCOMPARE(list->currentItem(), list->item(1));
    QTest::keyClick(search, Qt::Key_Return);
    QCOMPARE(opens.count(), 1);
    QCOMPARE(opens.takeFirst().at(0).toString(), second);
    search->setText(QStringLiteral("没有该工程"));
    QVERIFY(empty->isVisible() && search->isVisible() && !list->isVisible());
    QTest::keyClick(search, Qt::Key_Return);
    QCOMPARE(opens.count(), 0);
    search->clear();
    QVERIFY(list->isVisible() && !empty->isVisible());
    QCOMPARE(list->currentItem(), list->item(0));
    home.setRecentFiles({}, {}, [](const QString &) { return QIcon{}; });
    QVERIFY(empty->isVisible() && !search->isVisible());
    QTRY_VERIFY(gallery->mapTo(&home, QPoint()).y() < empty->mapTo(&home, QPoint()).y());
}

void TstUi::homeRecentSearchKeepsUnsavedProject()
{
    QSettings settings;
    const auto oldRecents = settings.value("recentFiles");
    const auto oldPins = settings.value("pinnedRecentFiles");
    const auto restore = qScopeGuard(
        [&]
        {
            for (const auto &[key, value] :
                 {std::pair{QStringLiteral("recentFiles"), oldRecents},
                  std::pair{QStringLiteral("pinnedRecentFiles"), oldPins}})
            {
                if (value.isValid())
                    settings.setValue(key, value);
                else
                    settings.remove(key);
            }
        });
    settings.remove("recentFiles");
    settings.remove("pinnedRecentFiles");
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    for (const auto &folder : {QStringLiteral("课程设计"), QStringLiteral("期末复习")})
    {
        QVERIFY(QDir(directory.path()).mkdir(folder));
        const auto path = directory.filePath(folder + QStringLiteral("/项目计划.lingya"));
        QVERIFY(std::holds_alternative<qint64>(FileService::save(path, canvasProject(2, 1))));
        SettingsService::addRecentFile(path);
    }
    MainWindow window;
    window.resize(1050, 780);
    window.show();
    QVERIFY(window.renameRootTo(QStringLiteral("正在编辑的课程提纲")));
    auto *document = window.findChild<ProjectDocument *>();
    QVERIFY(document);
    const auto snapshot = ProjectJson::toJson(document->project());
    const auto revision = document->sessionRevision();
    window.showHomePage();
    auto *search = window.findChild<QLineEdit *>("homeRecentSearch");
    auto *list = window.findChild<QListWidget *>("homeRecentFiles");
    QVERIFY(search && list && search->isVisible());
    list->setFocus();
    QTRY_VERIFY(list->hasFocus());
    QTest::keyClick(list, Qt::Key_F, Qt::ControlModifier);
    QTRY_VERIFY(search->hasFocus());
    search->setText(QStringLiteral("项目计划"));
    const auto captureDirectory = qEnvironmentVariable("LINGYA_H065_CAPTURE_DIR");
    if (!captureDirectory.isEmpty())
        QVERIFY(QDir().mkpath(captureDirectory));
    auto *home = window.findChild<HomePage *>();
    auto *scroll = home->findChild<QScrollArea *>();
    auto *mindmap = home->findChild<QPushButton *>("homeTemplate_mindmap");
    auto *fishbone = home->findChild<QPushButton *>("homeTemplate_fishbone");
    auto *flowchart = home->findChild<QPushButton *>("homeTemplate_flowchart");
    auto *gantt = home->findChild<QPushButton *>("homeTemplate_gantt");
    QVERIFY(scroll && mindmap && fishbone && flowchart && gantt);
    for (const auto &[size, name] :
         {std::pair{QSize(1400, 850), QStringLiteral("01-最近工程.png")},
          std::pair{QSize(800, 640), QStringLiteral("02-最近工程窄窗.png")},
          std::pair{QSize(580, 640), QString()}})
    {
        window.resize(size);
        if (size.width() == 800)
            search->clear();
        // 先等滚动区完成换列和收宽，避免窄窗截图截到上一帧尚未重排的内容。
        QTRY_COMPARE(home->width(), size.width());
        QTRY_COMPARE(scroll->widget()->width(), scroll->viewport()->width());
        const auto contained = [scroll](QWidget *widget)
        {
            const int left = widget->mapTo(scroll->viewport(), QPoint()).x();
            return left >= 0 && left + widget->width() <= scroll->viewport()->width();
        };
        QTRY_VERIFY(contained(search) && contained(list) && contained(gantt));
        if (size.width() == 1400)
            QTRY_COMPARE(mindmap->y(), gantt->y());
        else if (size.width() == 800)
        {
            QTRY_COMPARE(mindmap->y(), fishbone->y());
            QTRY_COMPARE(flowchart->y(), gantt->y());
            QTRY_VERIFY(flowchart->y() > mindmap->y());
        }
        else
            QTRY_VERIFY(mindmap->y() < fishbone->y() && fishbone->y() < flowchart->y() &&
                        flowchart->y() < gantt->y());
        QTRY_VERIFY(list->visualItemRect(list->item(1)).isValid());
        QTRY_VERIFY(list->visualItemRect(list->item(1)).bottom() < list->viewport()->height());
        if (size.width() >= 800)
            QVERIFY(search->fontMetrics().horizontalAdvance(search->placeholderText()) + 32 <
                    search->width());
        if (!captureDirectory.isEmpty() && !name.isEmpty())
            QVERIFY(window.grab().save(QDir(captureDirectory).filePath(name)));
    }
    search->setText(QStringLiteral("课程设计 项目"));
    bool asked = false;
    QTimer::singleShot(0, &window,
                       [&]
                       {
                           auto *box =
                               qobject_cast<QMessageBox *>(QApplication::activeModalWidget());
                           if (box && box->button(QMessageBox::Cancel))
                           {
                               asked = true;
                               box->button(QMessageBox::Cancel)->click();
                           }
                       });
    QTest::keyClick(search, Qt::Key_Return);
    QVERIFY(asked);
    QVERIFY(search->isVisible());
    QCOMPARE(ProjectJson::toJson(document->project()), snapshot);
    QCOMPARE(document->sessionRevision(), revision);
    QVERIFY(document->isModified());
}
