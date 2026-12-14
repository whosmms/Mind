void TstUi::commandSearchPreservesExistingShortcut()
{
    const auto previous = AppearanceService::read();
    const auto previousStyle = qApp->styleSheet();
    const auto restore = qScopeGuard(
        [&]
        {
            AppearanceService::write(previous);
            qApp->setStyleSheet(previousStyle);
        });
    auto legacy = previous;
    const auto shortcut = QKeySequence(QStringLiteral("Ctrl+Shift+P"));
    legacy.shortcuts.clear();
    legacy.shortcuts.insert("showSearch", shortcut.toString(QKeySequence::PortableText));
    QVERIFY(std::holds_alternative<bool>(AppearanceService::write(legacy)));
    MainWindow window;
    window.show();
    auto *content = window.findChild<QAction *>("showSearch");
    auto *commands = window.findChild<QAction *>("showCommandSearch");
    auto *preferences = window.findChild<QAction *>("showPreferences");
    QVERIFY(content && commands && preferences);
    QCOMPARE(content->shortcut(), shortcut);
    QVERIFY(commands->shortcut().isEmpty());
    auto *query = window.findChild<QLineEdit *>("commandSearchInput");
    QVERIFY(query && query->isVisible());
    QVERIFY(!query->toolTip().contains(shortcut.toString(QKeySequence::NativeText)));
    QTest::mouseClick(query, Qt::LeftButton);
    QCOMPARE(window.focusWidget(), query);
    for (bool releaseBinding : {false, true})
    {
        QTimer::singleShot(
            0, &window,
            [&]
            {
                auto *dialog = window.findChild<QDialog *>("preferencesDialog");
                QVERIFY(dialog);
                const auto done = qScopeGuard(
                    [dialog]
                    {
                        if (dialog->isVisible())
                            dialog->reject();
                    });
                auto *owner = dialog->findChild<QKeySequenceEdit *>("shortcut_showSearch");
                auto *newKey = dialog->findChild<QKeySequenceEdit *>("shortcut_showCommandSearch");
                QVERIFY(owner && newKey && newKey->keySequence().isEmpty());
                if (releaseBinding)
                    owner->setKeySequence(QKeySequence::Find);
                dialog->findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Save)->click();
                QCOMPARE(dialog->result(), int(QDialog::Accepted));
            });
        preferences->trigger();
        QCOMPARE(commands->shortcut(), releaseBinding ? shortcut : QKeySequence{});
        QCOMPARE(content->shortcut(), releaseBinding ? QKeySequence(QKeySequence::Find) : shortcut);
        QCOMPARE(AppearanceService::read().shortcuts.contains("showCommandSearch"), false);
    }
    auto disabled = AppearanceService::read();
    disabled.shortcuts.insert("showCommandSearch", QString{});
    QVERIFY(std::holds_alternative<bool>(AppearanceService::write(disabled)));
    MainWindow again;
    again.show();
    auto *noKey = again.findChild<QAction *>("showCommandSearch");
    QVERIFY(noKey && noKey->isEnabled() && noKey->shortcut().isEmpty());
    auto *againQuery = again.findChild<QLineEdit *>("commandSearchInput");
    QVERIFY(againQuery && againQuery->isVisible());
    QVERIFY(!againQuery->toolTip().contains(shortcut.toString(QKeySequence::NativeText)));
}

void TstUi::commandSearchFiltersAndExecutes()
{
    MainWindow window;
    loadEditorFixture(window, canvasProject(2, 1));
    window.resize(800, 610);
    window.show();
    window.activateWindow();
    QTRY_VERIFY(window.isActiveWindow());
    auto *open = window.findChild<QAction *>("showCommandSearch");
    auto *fit = window.findChild<QAction *>("fitTopic");
    auto *doc = window.findChild<ProjectDocument *>();
    auto *query = window.findChild<QLineEdit *>("commandSearchInput");
    auto *list = window.findChild<QListWidget *>("commandSearchResults");
    QVERIFY(open && fit && doc && query && list);
    QCOMPARE(open->shortcut(), QKeySequence(QStringLiteral("Ctrl+Shift+P")));
    QVERIFY(query->toolTip().contains(open->shortcut().toString(QKeySequence::NativeText)));
    fit->setShortcut(QKeySequence(QStringLiteral("Ctrl+Alt+8")));
    QSignalSpy executed(fit, &QAction::triggered);
    const auto revision = doc->sessionRevision();
    auto *view = window.findChild<QGraphicsView *>("topicPreview");
    view->setFocus();
    QVERIFY(QTest::qWaitForWindowActive(&window));
    QTRY_VERIFY(view->hasFocus());
    QTRY_COMPARE(QGuiApplication::focusWindow(), window.windowHandle());
    QTest::keyClick(view, Qt::Key_P, Qt::ControlModifier | Qt::ShiftModifier);
    QTRY_VERIFY(query->hasFocus());
    QVERIFY(!QApplication::activeModalWidget());
    QCOMPARE(list->currentRow(), 0);
    query->setText(QStringLiteral("视图 画布"));
    QVERIFY(list->count() > 2);
    QCOMPARE(list->currentRow(), 0);
    QTest::keyClick(query, Qt::Key_Down);
    QCOMPARE(list->currentRow(), 1);
    QTest::keyClick(query, Qt::Key_Up);
    QCOMPARE(list->currentRow(), 0);
    query->setText(QStringLiteral("导出"));
    QCOMPARE(list->findItems(QStringLiteral("导出工作表"), Qt::MatchContains).size(), 1);
    query->setText(QStringLiteral("ctrl+alt+8"));
    QCOMPARE(list->count(), 1);
    QVERIFY(list->currentItem()->text().contains(QStringLiteral("适应")));
    QVERIFY(list->currentItem()->toolTip().contains(QStringLiteral("Ctrl+Alt+8")));
    const auto capture = qEnvironmentVariable("LINGYA_TOP_COMMAND_CAPTURE_DIR");
    if (!capture.isEmpty())
        QVERIFY(window.grab().save(QDir(capture).filePath(QStringLiteral("按快捷键筛选.png"))));
    QInputMethodEvent preedit(QStringLiteral("shi"), {});
    QApplication::sendEvent(query, &preedit);
    QTest::keyClick(query, Qt::Key_Return);
    QCOMPARE(executed.count(), 0);
    QInputMethodEvent endPreedit;
    QApplication::sendEvent(query, &endPreedit);
    QTest::keyClick(query, Qt::Key_Return);
    QCOMPARE(executed.count(), 1);
    QVERIFY(query->text().isEmpty());
    QTRY_VERIFY(view->hasFocus());
    QCOMPARE(doc->sessionRevision(), revision);
}

void TstUi::commandSearchHonorsContextAndDismissal()
{
    MainWindow window;
    window.resize(800, 610);
    window.show();
    auto *open = window.findChild<QAction *>("showCommandSearch");
    auto *flow = window.findChild<QAction *>("addFlowNode");
    auto *query = window.findChild<QLineEdit *>("commandSearchInput");
    auto *list = window.findChild<QListWidget *>("commandSearchResults");
    auto *empty = window.findChild<QLabel *>("commandSearchEmpty");
    QVERIFY(open && flow && query && list && empty);
    QSignalSpy executed(flow, &QAction::triggered);
    for (int context = 0; context < 3; ++context)
    {
        if (context == 1)
            loadEditorFixture(window,
                              ProjectFactory::createFlowchart(QStringLiteral("自动化流程")));
        if (context == 2)
            window.showHomePage();
        QVERIFY(open->isEnabled());
        open->trigger();
        query->setText(QStringLiteral("新增流程节点"));
        QCOMPARE(list->count(), context == 1 ? 1 : 0);
        if (context == 1)
        {
            const auto point = list->visualItemRect(list->currentItem()).center();
            flow->setEnabled(false);
            QTest::mouseClick(list->viewport(), Qt::LeftButton, Qt::NoModifier, point);
        }
        QTRY_VERIFY(empty->isVisible());
        QVERIFY(query->isVisible());
        if (context == 2)
        {
            query->setText(QStringLiteral("导入导图"));
            QCOMPARE(list->count(), 1);
            QVERIFY(list->currentItem()->toolTip().contains(QStringLiteral("文件")));
        }
        QTest::keyClick(query, Qt::Key_Escape);
        QVERIFY(query->text().isEmpty());
        QVERIFY(!list->isVisible() && !empty->isVisible());
    }
    QCOMPARE(executed.count(), 0);
}

void TstUi::topCommandBarStaysInSingleRow_data()
{
    QTest::addColumn<int>("width");
    QTest::addColumn<QString>("theme");
    QTest::newRow("compact") << 640 << QStringLiteral("mint");
    QTest::newRow("wide") << 1536 << QStringLiteral("mint");
    QTest::newRow("dark") << 1024 << QStringLiteral("dark");
}
void TstUi::topCommandBarStaysInSingleRow()
{
    QFETCH(int, width);
    QFETCH(QString, theme);
    MainWindow window;
    loadEditorFixture(window, std::get<Project>(TemplateLibrary::create("map-study")));
    window.setStyleSheet(AppearanceService::styleSheet(theme));
    window.resize(width, 760);
    window.show();
    auto *menu = window.menuBar();
    auto *strip = window.findChild<QWidget *>("topCommandBar");
    auto *account = menu->cornerWidget(Qt::TopRightCorner);
    auto *list = window.findChild<QListWidget *>("commandSearchResults");
    auto *query = window.findChild<QLineEdit *>("commandSearchInput");
    auto *panel = window.findChild<QFrame *>("commandResultsPanel");
    auto *home = window.findChild<QAction *>("showHomePage");
    QVERIFY(strip && account && list && panel && query && home);
    QSignalSpy executed(home, &QAction::triggered);
    // Windows 首次显示期间会先按展开的功能区计算最小宽度，待布局就绪后再取指定宽度。
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    QTRY_VERIFY(window.minimumWidth() <= width);
    window.resize(width, 760);
    QTRY_COMPARE(menu->width(), width);
    window.findChild<QAction *>("fitTopic")->trigger();
    QVERIFY(!panel->isVisible());
    const auto fileRect = menu->actionGeometry(menu->actions().first());
    QVERIFY(fileRect.right() < strip->geometry().left());
    QVERIFY(strip->geometry().right() < account->geometry().left());
    QVERIFY(menu->rect().contains(strip->geometry()));
    int right = 0;
    for (auto id : {"newProject", "openProject", "saveProject"})
    {
        auto *button = strip->findChild<QToolButton *>(QStringLiteral("chrome_") + id);
        QVERIFY(button && button->isVisible() && button->geometry().left() >= right);
        QCOMPARE(button->defaultAction(), window.findChild<QAction *>(id));
        right = button->geometry().right();
    }
    QVERIFY(right < query->geometry().left());
    QCOMPARE(strip->findChildren<QToolButton *>(QString(), Qt::FindDirectChildrenOnly).size(), 3);
    auto *ribbon = window.findChild<QTabWidget *>("ribbonTabs");
    auto *ribbonPage = qobject_cast<QScrollArea *>(ribbon->currentWidget());
    QVERIFY(ribbonPage);
    // 等功能区按最终窗口尺寸重新分组，可见按钮必须完整落在当前页内。
    const auto buttonsFit = [ribbonPage]
    {
        for (auto *item : ribbonPage->findChildren<QToolButton *>())
            if (item->isVisible() && !ribbonPage->viewport()->rect().contains(QRect(
                                         item->mapTo(ribbonPage->viewport(), QPoint()), item->size())))
                return false;
        return true;
    };
    QTRY_VERIFY(buttonsFit());
    const auto capture = qEnvironmentVariable("LINGYA_TOP_COMMAND_CAPTURE_DIR");
    if (!capture.isEmpty())
        QVERIFY(
            window.grab().save(QDir(capture).filePath(QStringLiteral("编辑器-%1.png").arg(width))));
    QTest::mouseClick(query, Qt::LeftButton);
    QTRY_VERIFY(panel->isVisible() && list->count() > 8);
    QVERIFY(window.rect().contains(panel->geometry()));
    QVERIFY(panel->y() >= query->mapTo(&window, query->rect().bottomLeft()).y());
    QCOMPARE(list->textElideMode(), Qt::ElideNone);
    QCOMPARE(list->item(0)->text(), QStringLiteral("返回首页"));
    QCOMPARE(list->item(1)->text(), QStringLiteral("新建"));
    QVERIFY(list->item(1)->data(Qt::StatusTipRole).toString().contains(QStringLiteral("Ctrl+N")));
    for (int i = 0; i < list->count(); ++i)
    {
        const auto title = list->item(i)->text();
        QVERIFY2(!title.contains(QStringLiteral("…")) && !title.contains("..."), qPrintable(title));
        QVERIFY2(list->fontMetrics().horizontalAdvance(title) + 54 <= list->viewport()->width(),
                 qPrintable(title));
    }
    QVERIFY(list->visualItemRect(list->item(1)).top() >
            list->visualItemRect(list->item(0)).bottom());
    QVERIFY(!list->horizontalScrollBar()->isVisible());
    if (!capture.isEmpty() && width == 1536)
        QVERIFY(window.grab().save(QDir(capture).filePath(QStringLiteral("展开命令.png"))));
    QTest::mouseClick(window.findChild<QGraphicsView *>("topicPreview")->viewport(),
                      Qt::LeftButton);
    QTRY_VERIFY(!panel->isVisible());
    const int originalWidth = strip->width();
    window.resize(width + 120, 760);
    QTRY_VERIFY(strip->width() > originalWidth);
    window.resize(width, 760);
    QTRY_COMPARE(strip->width(), originalWidth);
    QTest::mouseClick(query, Qt::LeftButton);
    QTest::mouseClick(list->viewport(), Qt::LeftButton, Qt::NoModifier,
                      list->visualItemRect(list->item(0)).center());
    QCOMPARE(executed.count(), 1);
    QTRY_VERIFY(window.findChild<QWidget *>("homePage")->isVisible());
    QVERIFY(!panel->isVisible() && account->isVisible());
    auto *cover = window.findChild<QLabel *>("homeCurrentPreview");
    QVERIFY(cover && !cover->pixmap().isNull());
    QCOMPARE(cover->isVisible(), width >= 760);
    auto *page = window.findChild<HomePage *>();
    auto *scroll = page->findChild<QScrollArea *>();
    auto *nav = page->findChild<QWidget *>("homeNavigation");
    QTRY_COMPARE(nav->geometry().right() + 1, scroll->geometry().left());
    QTRY_COMPARE(scroll->viewport()->width(), scroll->widget()->width());
    if (width == 640)
    {
        auto *map = page->findChild<QPushButton *>("homeTemplate_mindmap");
        auto *fish = page->findChild<QPushButton *>("homeTemplate_fishbone");
        QTRY_COMPARE(map->y(), fish->y());
    }
    if (!capture.isEmpty())
        QVERIFY(
            window.grab().save(QDir(capture).filePath(QStringLiteral("首页-%1.png").arg(width))));
}
