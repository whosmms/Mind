void TstUi::recentThumbnailsAndScenarioTemplates()
{
    auto single = ProjectFactory::createMindmap("保存测试");
    auto &tree = std::get<TreeSheet>(single.sheets.first());
    tree.nodes[tree.rootId].title = "中文标题";
    const auto render = [](const Project &p)
    { return TemplateGallery::recentPreview(p).pixmap(QSize(92, 44), 1.0).toImage(); };
    const auto cover = render(single);
    QVERIFY(!cover.isNull());
    tree.nodes[tree.rootId].title = "恢复快照验收";
    QCOMPARE(render(single), cover);
    const auto flow = std::get<Project>(TemplateLibrary::create("flow-ticket"));
    single.sheets.append(flow.sheets.first());
    single.activeSheetId = flow.activeSheetId;
    QVERIFY(render(single) != cover);
    QCOMPARE(render(single), render(flow));

    QTemporaryDir files;
    QVERIFY(files.isValid());
    QSettings settings;
    const auto oldRecents = settings.value("recentFiles");
    const auto oldPins = settings.value("pinnedRecentFiles");
    const auto singlePath = files.filePath("保存测试.lingya");
    const auto flowPath = files.filePath("工单分流.lingya");
    const auto restore = qScopeGuard(
        [&]
        {
            for (const auto &[key, value] :
                 {std::pair{QStringLiteral("recentFiles"), oldRecents},
                  std::pair{QStringLiteral("pinnedRecentFiles"), oldPins}})
                if (value.isValid())
                    settings.setValue(key, value);
                else
                    settings.remove(key);
        });
    settings.remove("recentFiles");
    settings.remove("pinnedRecentFiles");
    single.activeSheetId = std::get<TreeSheet>(single.sheets.first()).id;
    QVERIFY(std::holds_alternative<qint64>(FileService::save(singlePath, single)));
    QVERIFY(std::holds_alternative<qint64>(FileService::save(flowPath, flow)));
    SettingsService::addRecentFile(flowPath);
    SettingsService::addRecentFile(singlePath);
    MainWindow window;
    window.resize(920, 640);
    window.show();
    window.showHomePage();
    auto *list = window.findChild<QListWidget *>("homeRecentFiles");
    QVERIFY(list);
    auto *search = window.findChild<QLineEdit *>("homeRecentSearch");
    QVERIFY(search);
    search->setText(files.path());
    auto *row = list->currentItem();
    QVERIFY(row && row->text().contains("保存测试"));
    QTRY_COMPARE(row->icon().pixmap(QSize(92, 44), 1.0).toImage(), cover);
    const auto capture = qEnvironmentVariable("LINGYA_H066_CAPTURE_DIR");
    if (!capture.isEmpty())
        QVERIFY(list->grab().save(QDir(capture).filePath("最近工程.png")));
    auto *gallery = window.findChild<QPushButton *>("homeTemplateLibrary");
    QVERIFY(gallery &&
            gallery->text().contains(QString::number(TemplateLibrary::entries().size())));
    QTimer::singleShot(0, &window,
                       [&]
                       {
                           auto *dialog = window.findChild<QDialog *>("templateGallery");
                           QVERIFY(dialog);
                           const auto close = qScopeGuard(
                               [&]
                               {
                                   if (dialog->isVisible())
                                       dialog->reject();
                               });
                           auto *query = dialog->findChild<QLineEdit *>("templateSearch");
                           auto *matches = dialog->findChild<QListWidget *>("templateMatches");
                           QVERIFY(query && matches);
                           query->setText("甘特图 布展");
                           QVERIFY(matches->currentItem());
                           QCOMPARE(matches->currentItem()->data(Qt::UserRole).toString(),
                                    QString("gantt-exhibit"));
                           if (!capture.isEmpty())
                               QVERIFY(dialog->grab().save(QDir(capture).filePath("展览模板.png")));
                           QTest::keyClick(query, Qt::Key_Return);
                       });
    gallery->click();
    const auto &created = window.findChild<ProjectDocument *>()->project();
    QVERIFY(std::holds_alternative<GanttSheet>(created.sheets.first()));
    QCOMPARE(created.tasks.size(), 6);
    QCOMPARE(created.tasks.at(4).predecessorIds.size(), 2);
    QVERIFY(created.tasks.last().milestone);
}

void TstUi::layoutCardsShowEditableStructures()
{
    TemplateGallery gallery(false);
    auto *tabs = gallery.findChild<QTabWidget *>("templateKinds");
    QVERIFY(tabs);
    const QVector<QStringList> kinds{
        {"layout-map-radial", "layout-map-matrix", "layout-map-steps"},
        {"layout-fish-chain", "layout-fish-pair", "layout-fish-eight"},
        {"layout-flow-serpentine", "layout-flow-parallel", "layout-flow-loop"},
        {"layout-gantt-parallel", "layout-gantt-stagger", "layout-gantt-gates"}};
    const auto capture = qEnvironmentVariable("LINGYA_LAYOUT_CAPTURE_DIR");
    for (int group = 0; group < kinds.size(); ++group)
    {
        tabs->setCurrentIndex(group);
        QVector<QImage> images;
        for (const auto &id : kinds[group])
        {
            gallery.show();
            auto *card = tabs->currentWidget()->findChild<QToolButton *>("template_" + id);
            QVERIFY(card);
            QTRY_VERIFY(card->isVisibleTo(&gallery));
            const auto image = card->icon().pixmap(card->iconSize()).toImage();
            QVERIFY(!image.isNull());
            QVERIFY(!images.contains(image));
            images.append(image);
            if (!capture.isEmpty() && id == kinds[group].first())
                QVERIFY(gallery.grab().save(QDir(capture).filePath(tabs->tabText(group) + ".png")));
            QTest::mouseClick(card, Qt::LeftButton);
            QCOMPARE(gallery.result(), int(QDialog::Accepted));
            QCOMPARE(gallery.templateId, id);
        }
    }
    MainWindow window;
    loadEditorFixture(window, canvasProject(2, 1));
    auto *doc = window.findChild<ProjectDocument *>();
    auto *history = window.findChild<CommandService *>();
    const auto before = ProjectJson::toJson(doc->project());
    runEditor(window, "showTemplateGallery", "templateGallery",
              [](QDialog *dialog)
              {
                  auto *button = dialog->findChild<QToolButton *>("template_layout-map-radial");
                  QVERIFY(button);
                  button->click();
              });
    const auto &tree = std::get<TreeSheet>(doc->project().sheets.last());
    QCOMPARE(tree.name, QStringLiteral("放射星图"));
    QCOMPARE(tree.nodes.size(), 9);
    QCOMPARE(tree.id, doc->project().activeSheetId);
    history->undo();
    QCOMPARE(ProjectJson::toJson(doc->project()), before);
}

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
    QCOMPARE(list->textElideMode(), Qt::ElideNone);
    QVERIFY(list->wordWrap());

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
    const QString longTitle = QStringLiteral("跨学期课程设计与知识复盘").repeated(9);
    home.setRecentFiles({other, files.filePath(longTitle + QStringLiteral(".lingya"))}, {},
                        [](const QString &) { return QIcon{}; });
    home.resize(640, 640);
    QTRY_VERIFY(list->item(1)->sizeHint().height() > list->item(0)->sizeHint().height());
    QVERIFY(list->item(1)->text().startsWith(longTitle));
    const int narrowHeight = list->item(1)->sizeHint().height();
    home.resize(1320, 720);
    QTRY_VERIFY(list->item(1)->sizeHint().height() < narrowHeight);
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
    QVERIFY(QTest::qWaitForWindowActive(&window));
    QTRY_VERIFY(list->hasFocus());
    QTRY_COMPARE(QGuiApplication::focusWindow(), window.windowHandle());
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
