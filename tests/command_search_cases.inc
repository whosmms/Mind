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
    QTimer::singleShot(0, &window,
                       [&]
                       {
                           auto *dialog = window.findChild<QDialog *>("commandSearchDialog");
                           QVERIFY(dialog);
                           const auto done = qScopeGuard([dialog] { dialog->reject(); });
                           QVERIFY(!dialog->findChild<QLabel *>("commandSearchShortcut"));
                       });
    QTest::mouseClick(window.menuBar(), Qt::LeftButton, Qt::NoModifier,
                      window.menuBar()->actionGeometry(commands).center());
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
    QVERIFY(again.menuBar()->actionGeometry(noKey).isValid());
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
    QVERIFY(open && fit && doc);
    QCOMPARE(open->shortcut(), QKeySequence(QStringLiteral("Ctrl+Shift+P")));
    QVERIFY(window.menuBar()->actionGeometry(open).intersects(window.menuBar()->rect()));
    fit->setShortcut(QKeySequence(QStringLiteral("Ctrl+Alt+8")));
    QSignalSpy executed(fit, &QAction::triggered);
    const auto revision = doc->sessionRevision();
    bool visited = false;
    QTimer::singleShot(
        0, &window,
        [&]
        {
            auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
            QVERIFY(dialog);
            const auto cleanup = qScopeGuard(
                [dialog]
                {
                    if (dialog->isVisible())
                        dialog->reject();
                });
            visited = true;
            auto *query = dialog->findChild<QLineEdit *>("commandSearchInput");
            auto *list = dialog->findChild<QTreeWidget *>("commandSearchResults");
            QVERIFY(query && list && list->topLevelItemCount() > 2);
            auto *hint = dialog->findChild<QLabel *>("commandSearchShortcut");
            QVERIFY(hint && hint->isVisible());
            QCOMPARE(hint->text(), open->shortcut().toString(QKeySequence::NativeText));
            query->setText(QStringLiteral("视图 画布"));
            QCOMPARE(list->currentItem(), list->topLevelItem(0));
            QTest::keyClick(query, Qt::Key_Down);
            QCOMPARE(list->currentItem(), list->topLevelItem(1));
            QTest::keyClick(query, Qt::Key_Up);
            QCOMPARE(list->currentItem(), list->topLevelItem(0));
            const QString dir = qEnvironmentVariable("LINGYA_H065_CAPTURE_DIR");
            if (!dir.isEmpty())
                QVERIFY(QDir().mkpath(dir) &&
                        dialog->grab().save(QDir(dir).filePath("02-command-search.png")));
            query->setText(QStringLiteral("导出"));
            QCOMPARE(list->findItems(QStringLiteral("导出工作表"), Qt::MatchContains).size(), 1);
            query->setText(QStringLiteral("ctrl+alt+8"));
            QCOMPARE(list->topLevelItemCount(), 1);
            QVERIFY(list->currentItem()->text(0).contains(QStringLiteral("适应")));
            QVERIFY(list->currentItem()->text(2).contains(QStringLiteral("Ctrl+Alt+8")));
            QTest::keyClick(query, Qt::Key_Return);
        });
    QTest::keyClick(&window, Qt::Key_P, Qt::ControlModifier | Qt::ShiftModifier);
    QTRY_VERIFY(visited);
    QCOMPARE(executed.count(), 1);
    QCOMPARE(doc->sessionRevision(), revision);
}

void TstUi::commandSearchHonorsContextAndDismissal()
{
    MainWindow window;
    window.resize(800, 610);
    window.show();
    auto *open = window.findChild<QAction *>("showCommandSearch");
    auto *flow = window.findChild<QAction *>("addFlowNode");
    QVERIFY(open && flow);
    QSignalSpy executed(flow, &QAction::triggered);
    for (int context = 0; context < 3; ++context)
    {
        if (context == 1)
            loadEditorFixture(window,
                              ProjectFactory::createFlowchart(QStringLiteral("自动化流程")));
        if (context == 2)
            window.showHomePage();
        QVERIFY(open->isEnabled());
        bool visited = false;
        QTimer::singleShot(
            0, &window,
            [&]
            {
                auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
                QVERIFY(dialog);
                const auto cleanup = qScopeGuard(
                    [dialog]
                    {
                        if (dialog->isVisible())
                            dialog->reject();
                    });
                visited = true;
                auto *query = dialog->findChild<QLineEdit *>("commandSearchInput");
                auto *list = dialog->findChild<QTreeWidget *>("commandSearchResults");
                auto *empty = dialog->findChild<QLabel *>("commandSearchEmpty");
                QVERIFY(query && list && empty);
                query->setText(QStringLiteral("新增流程节点"));
                QCOMPARE(list->topLevelItemCount(), context == 1 ? 1 : 0);
                if (context == 1)
                {
                    // 结果出现后动作失效，点击旧行也不得执行原命令。
                    flow->setEnabled(false);
                    const auto point = list->visualItemRect(list->currentItem()).center();
                    QTest::mouseClick(list->viewport(), Qt::LeftButton, Qt::NoModifier, point);
                    QVERIFY(dialog->isVisible());
                }
                QVERIFY(empty->isVisible());
                if (context == 2)
                {
                    query->setText(QStringLiteral("导入导图"));
                    QCOMPARE(list->topLevelItemCount(), 1);
                    QCOMPARE(list->currentItem()->text(1), QStringLiteral("文件"));
                }
                QTest::keyClick(query, Qt::Key_Escape);
            });
        const auto target = window.menuBar()->actionGeometry(open).center();
        QTest::mouseClick(window.menuBar(), Qt::LeftButton, Qt::NoModifier, target);
        QTRY_VERIFY(visited);
    }
    QCOMPARE(executed.count(), 0);
}
