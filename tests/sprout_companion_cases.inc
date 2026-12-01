void TstUi::sproutOpensAiByClickAndKeyboard()
{
    registerAiMetaTypes();
    FakeAiProvider provider;
    SessionSecretStore store;
    AiService service(&provider, &store);
    MainWindow window;
    window.setAiServiceForTest(&service);
    window.show();
    auto *sprout = window.findChild<QAbstractButton *>("sproutCompanion");
    auto *doc = window.findChild<ProjectDocument *>();
    auto *commands = window.findChild<CommandService *>();
    QVERIFY(sprout && doc && commands);
    QTRY_VERIFY(sprout->isVisible());
    QVERIFY(!sprout->accessibleName().isEmpty());
    QVERIFY(sprout->focusPolicy() & Qt::TabFocus);
    const auto revision = doc->sessionRevision();
    QSignalSpy changes(doc, &ProjectDocument::changed);
    QSignalSpy serviceStates(&service, &AiService::stateChanged);
    QSignalSpy clicks(sprout, &QAbstractButton::clicked);

    // 在模态循环内确认是真实的创作面板，同时保证断言失败时也能退出弹窗。
    int openings = 0;
    bool sawOtherDialog = false;
    QTimer closeOnOpen;
    connect(&closeOnOpen, &QTimer::timeout, &window,
            [&]
            {
                if (auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget()))
                {
                    if (dialog->objectName() == "aiWorkspace" &&
                        dialog->findChild<AiPanel *>("hostAiPanel"))
                        ++openings;
                    else
                        sawOtherDialog = true;
                    dialog->reject();
                }
            });
    closeOnOpen.start(10);
    QTest::mouseClick(sprout, Qt::LeftButton);
    QTRY_COMPARE(openings, 1);
    QCOMPARE(clicks.count(), 1);
    sprout->setFocus(Qt::TabFocusReason);
    QTest::keyClick(sprout, Qt::Key_Space);
    QTRY_COMPARE(openings, 2);
    QCOMPARE(clicks.count(), 2);
    sprout->setFocus(Qt::TabFocusReason);
    QTest::keyClick(sprout, Qt::Key_Return);
    QTRY_COMPARE(openings, 3);
    QCOMPARE(clicks.count(), 3);
    QVERIFY(!sawOtherDialog);
    QCOMPARE(serviceStates.count(), 0);
    QCOMPARE(changes.count(), 0);
    QCOMPARE(doc->sessionRevision(), revision);
    QVERIFY(!doc->isModified());
    QVERIFY(!commands->canUndo());
}

void TstUi::sproutDragStaysInsideEditor()
{
    QSettings settings;
    const QString key = QStringLiteral("appearance/sproutPosition");
    const auto prior = settings.value(key);
    const auto restore = qScopeGuard(
        [&]
        {
            if (prior.isValid())
                settings.setValue(key, prior);
            else
                settings.remove(key);
        });
    settings.remove(key);
    FakeAiProvider provider;
    SessionSecretStore store;
    AiService service(&provider, &store);
    MainWindow window;
    window.setAiServiceForTest(&service);
    loadEditorFixture(window, canvasProject(2, 1));
    window.resize(1200, 760);
    window.show();
    auto *sprout = window.findChild<QAbstractButton *>("sproutCompanion");
    auto *doc = window.findChild<ProjectDocument *>();
    auto *commands = window.findChild<CommandService *>();
    QVERIFY(sprout && doc && commands);
    auto *area = sprout->parentWidget();
    QTRY_VERIFY(area->rect().contains(sprout->geometry()) && sprout->isVisible());
    const auto revision = doc->sessionRevision();
    const auto anchor = sprout->rect().center();
    const auto captures = qEnvironmentVariable("LINGYA_SPROUT_CAPTURE_DIR");
    if (!captures.isEmpty())
        QVERIFY(QDir().mkpath(captures));
    auto capture = [&](QWidget *widget, const QString &name)
    { return captures.isEmpty() || widget->grab().save(QDir(captures).filePath(name + ".png")); };
    auto moveWithButton = [&](const QPoint &global)
    {
        QMouseEvent move(QEvent::MouseMove, sprout->mapFromGlobal(global), global, Qt::NoButton,
                         Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(sprout, &move);
    };

    int dialogs = 0;
    QTimer dismissUnexpectedDialog;
    connect(&dismissUnexpectedDialog, &QTimer::timeout, &window,
            [&]
            {
                if (auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget()))
                {
                    ++dialogs;
                    dialog->reject();
                }
            });
    dismissUnexpectedDialog.start(10);
    QSignalSpy clicks(sprout, &QAbstractButton::clicked);
    // 离屏平台没有系统指针跨窗派发，直接发送 Qt 在边界处派发的进入、离开事件。
    QEvent leave(QEvent::Leave);
    QCoreApplication::sendEvent(sprout, &leave);
    QVERIFY(capture(&window, QStringLiteral("01-编辑器")));
    QVERIFY(capture(sprout, QStringLiteral("02-待机")));
    QEnterEvent enter(anchor, sprout->mapTo(&window, anchor), sprout->mapToGlobal(anchor));
    QCoreApplication::sendEvent(sprout, &enter);
    QVERIFY(capture(sprout, QStringLiteral("03-悬停")));

    const QPoint start = sprout->pos();
    const QPoint middle = area->mapToGlobal(area->rect().center());
    QTest::mousePress(sprout, Qt::LeftButton, Qt::NoModifier, anchor);
    moveWithButton(middle);
    QTRY_VERIFY((sprout->pos() - start).manhattanLength() > QApplication::startDragDistance());
    QVERIFY((sprout->mapToGlobal(anchor) - middle).manhattanLength() <= 2);
    QVERIFY(capture(sprout, QStringLiteral("04-拖动")));
    QVERIFY(!settings.contains(key));
    QTest::mouseRelease(sprout, Qt::LeftButton, Qt::NoModifier, sprout->mapFromGlobal(middle));
    QCOMPARE(clicks.count(), 0);
    QCOMPARE(dialogs, 0);
    QVERIFY(settings.contains(key));
    {
        MainWindow reopened;
        reopened.resize(window.size());
        reopened.show();
        auto *other = reopened.findChild<QAbstractButton *>("sproutCompanion");
        QVERIFY(other);
        QTRY_VERIFY(other->isVisible());
        auto *otherArea = other->parentWidget();
        QTRY_VERIFY(
            (other->mapTo(otherArea, anchor) - otherArea->rect().center()).manhattanLength() <= 4);
    }

    // 拖到右下角以外，再缩小窗口，精灵始终可点；返回首页后应让出编辑空间。
    QTest::mousePress(sprout, Qt::LeftButton, Qt::NoModifier, anchor);
    const auto outside = area->mapToGlobal(area->rect().bottomRight() + QPoint(150, 150));
    moveWithButton(outside);
    QTest::mouseRelease(sprout, Qt::LeftButton, Qt::NoModifier, sprout->mapFromGlobal(outside));
    QVERIFY(area->rect().contains(sprout->geometry()));
    const auto oldArea = area->width();
    window.resize(800, 600);
    QTRY_VERIFY(area->width() < oldArea && area->rect().contains(sprout->geometry()));
    window.showHomePage();
    QVERIFY(!sprout->isVisible());
    auto *resume = window.findChild<QPushButton *>("homeContinue");
    QVERIFY(resume && resume->isVisible());
    resume->click();
    QTRY_VERIFY(sprout->isVisible() && area->rect().contains(sprout->geometry()));
    QCOMPARE(area->childAt(sprout->mapTo(area, anchor)), sprout);
    QCOMPARE(clicks.count(), 0);
    QCOMPARE(dialogs, 0);
    QCOMPARE(doc->sessionRevision(), revision);
    QVERIFY(!commands->canUndo());
}

void TstUi::sproutVisibilityPreference()
{
    const auto prefs = AppearanceService::read();
    const auto style = qApp->styleSheet();
    const auto restore = qScopeGuard(
        [&]
        {
            AppearanceService::write(prefs);
            qApp->setStyleSheet(style);
        });
    MainWindow window;
    window.show();
    auto *sprout = window.findChild<QAbstractButton *>("sproutCompanion");
    auto *settings = window.findChild<QAction *>("showPreferences");
    QVERIFY(sprout && settings);
    QVERIFY(sprout->isVisible());
    for (const bool save : {false, true})
    {
        QTimer::singleShot(
            0, &window,
            [&window, save]
            {
                auto *dialog = window.findChild<QDialog *>("preferencesDialog");
                QVERIFY(dialog);
                const auto close = qScopeGuard([&] { dialog->reject(); });
                auto *option = dialog->findChild<QCheckBox *>("preferenceSproutVisible");
                auto *buttons = dialog->findChild<QDialogButtonBox *>();
                QVERIFY(option && buttons && option->isChecked());
                option->setChecked(false);
                buttons->button(save ? QDialogButtonBox::Save : QDialogButtonBox::Cancel)->click();
            });
        settings->trigger();
        QCOMPARE(sprout->isVisible(), !save);
    }
    MainWindow reopened;
    reopened.show();
    auto *other = reopened.findChild<QAbstractButton *>("sproutCompanion");
    auto *ai = reopened.findChild<QAction *>("showAiWorkspace");
    QVERIFY(other && !other->isVisible());
    QVERIFY(ai && ai->isEnabled());
}
