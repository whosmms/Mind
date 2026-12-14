namespace
{
void moveSproutPointer(QWidget *sprout, const QPoint &global)
{
    QMouseEvent move(QEvent::MouseMove, sprout->mapFromGlobal(global), global, Qt::NoButton,
                     Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(sprout, &move);
}

bool captureSprout(QWidget *widget, const QString &name)
{
    const QString directory = qEnvironmentVariable("LINGYA_SPROUT_CAPTURE_DIR");
    return directory.isEmpty() || (QDir().mkpath(directory) &&
                                   widget->grab().save(QDir(directory).filePath(name + ".png")));
}

auto isolateSproutGeometryAndMotion()
{
    QSettings settings;
    QVariantMap prior;
    for (const auto *key :
         {"appearance/sproutHeight", "appearance/sproutPosition", "appearance/sproutMotionPaused"})
    {
        prior.insert(key, settings.value(key));
        settings.remove(key);
    }
    return qScopeGuard(
        [prior]
        {
            QSettings restored;
            for (auto it = prior.cbegin(); it != prior.cend(); ++it)
            {
                if (it.value().isValid())
                    restored.setValue(it.key(), it.value());
                else
                    restored.remove(it.key());
            }
        });
}

// 经实际菜单打开子菜单并单击叶子项，覆盖首页对命令启用状态的管理。
void chooseSproutAction(QAbstractButton *sprout, const char *actionName,
                        const char *submenuName = nullptr)
{
    auto *menu = sprout->findChild<QMenu *>("sproutContextMenu");
    QVERIFY(menu);
    sprout->setFocus(Qt::TabFocusReason);
    QTest::keyClick(sprout, Qt::Key_F10, Qt::ShiftModifier);
    QTRY_VERIFY(menu->isVisible());
    const auto closeMenu = qScopeGuard([menu] { menu->close(); });
    QMenu *owner = menu;
    if (submenuName)
    {
        owner = menu->findChild<QMenu *>(submenuName);
        QVERIFY(owner && owner->menuAction()->isEnabled());
        QTest::mouseClick(menu, Qt::LeftButton, Qt::NoModifier,
                          menu->actionGeometry(owner->menuAction()).center());
        QTRY_VERIFY(owner->isVisible());
        if (qstrcmp(actionName, "sproutTopLeft") == 0)
            QVERIFY(captureSprout(owner, QStringLiteral("08-停放位置")));
        if (qstrcmp(actionName, "sproutSizeSmall") == 0)
            QVERIFY(captureSprout(owner, QStringLiteral("09-大小选择")));
    }
    auto *action = owner->findChild<QAction *>(actionName);
    QVERIFY(action && action->isEnabled());
    const QRect geometry = owner->actionGeometry(action);
    QVERIFY(geometry.isValid());
    QTest::mouseClick(owner, Qt::LeftButton, Qt::NoModifier, geometry.center());
    QTRY_VERIFY(!menu->isVisible());
}
} // namespace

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
    const auto projectId = doc->project().id;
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
    window.showHomePage();
    auto *resume = window.findChild<QPushButton *>("homeContinue");
    QVERIFY(resume && resume->isVisible() && sprout->isVisible());
    QTest::mouseClick(sprout, Qt::LeftButton);
    QTRY_COMPARE(openings, 4);
    QCOMPARE(clicks.count(), 4);
    QVERIFY(!resume->isVisible());
    QCOMPARE(doc->project().id, projectId);
    QVERIFY(!sawOtherDialog);
    QCOMPARE(serviceStates.count(), 0);
    QCOMPARE(changes.count(), 0);
    QCOMPARE(doc->sessionRevision(), revision);
    QVERIFY(!doc->isModified());
    QVERIFY(!commands->canUndo());
}

void TstUi::sproutMovesAcrossMainWindow()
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
    QWidget *area = &window;
    QCOMPARE(sprout->parentWidget(), area);
    QTRY_VERIFY(area->rect().contains(sprout->geometry()) && sprout->isVisible());
    QTRY_VERIFY(window.centralWidget()->geometry().contains(sprout->geometry()));
    const auto revision = doc->sessionRevision();
    const auto anchor = sprout->rect().center();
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
    QVERIFY(captureSprout(&window, QStringLiteral("01-编辑器")));
    QVERIFY(captureSprout(sprout, QStringLiteral("02-待机")));
    QEnterEvent enter(anchor, sprout->mapTo(&window, anchor), sprout->mapToGlobal(anchor));
    QCoreApplication::sendEvent(sprout, &enter);
    QVERIFY(captureSprout(sprout, QStringLiteral("03-悬停")));

    const QPoint start = sprout->pos();
    const QPoint middle = area->mapToGlobal(area->rect().center());
    QTest::mousePress(sprout, Qt::LeftButton, Qt::NoModifier, anchor);
    moveSproutPointer(sprout, middle);
    QTRY_VERIFY((sprout->pos() - start).manhattanLength() > QApplication::startDragDistance());
    QVERIFY((sprout->mapToGlobal(anchor) - middle).manhattanLength() <= 2);
    QVERIFY(captureSprout(sprout, QStringLiteral("04-拖动")));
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

    auto *ribbon = window.findChild<QWidget *>("editorRibbon");
    auto *outline = window.findChild<QDockWidget *>("outlineDock");
    QVERIFY(ribbon && outline);
    for (QWidget *panel : {ribbon, static_cast<QWidget *>(outline)})
    {
        QVERIFY(panel->isVisible());
        const QPoint target = panel->mapTo(&window, panel->rect().center());
        QVERIFY(!window.centralWidget()->geometry().contains(target));
        const auto global = window.mapToGlobal(target);
        QTest::mousePress(sprout, Qt::LeftButton, Qt::NoModifier, anchor);
        moveSproutPointer(sprout, global);
        QTest::mouseRelease(sprout, Qt::LeftButton, Qt::NoModifier, sprout->mapFromGlobal(global));
        QCOMPARE(window.childAt(target), sprout);
        if (panel == ribbon)
            QVERIFY(captureSprout(&window, QStringLiteral("05-工具栏")));
    }

    // 拖到窗口外再缩窄，角色仍在窗口内；首页和编辑器共用同一个停放位置。
    QTest::mousePress(sprout, Qt::LeftButton, Qt::NoModifier, anchor);
    const auto outside = area->mapToGlobal(area->rect().bottomRight() + QPoint(150, 150));
    moveSproutPointer(sprout, outside);
    QTest::mouseRelease(sprout, Qt::LeftButton, Qt::NoModifier, sprout->mapFromGlobal(outside));
    QVERIFY(area->rect().contains(sprout->geometry()));
    const auto oldArea = area->width();
    window.resize(800, 600);
    QTRY_VERIFY(area->width() < oldArea && area->rect().contains(sprout->geometry()));
    window.showHomePage();
    QVERIFY(sprout->isVisible());
    QCOMPARE(area->childAt(sprout->mapTo(area, anchor)), sprout);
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

void TstUi::sproutResizesAndRemembersSize()
{
    const QString sizeKey = QStringLiteral("appearance/sproutHeight");
    const QString positionKey = QStringLiteral("appearance/sproutPosition");
    QSettings settings;
    const auto formerSize = settings.value(sizeKey);
    const auto formerPosition = settings.value(positionKey);
    const auto restore = qScopeGuard(
        [&]
        {
            if (formerSize.isValid())
                settings.setValue(sizeKey, formerSize);
            else
                settings.remove(sizeKey);
            if (formerPosition.isValid())
                settings.setValue(positionKey, formerPosition);
            else
                settings.remove(positionKey);
        });
    settings.remove(sizeKey);
    settings.setValue(positionKey, QPointF(1, 1));
    MainWindow window;
    window.resize(1100, 740);
    window.show();
    auto *sprout = window.findChild<QAbstractButton *>("sproutCompanion");
    auto *doc = window.findChild<ProjectDocument *>();
    QVERIFY(sprout && doc && sprout->isVisible());
    const auto revision = doc->sessionRevision();
    // 单独检查手柄是否发出 clicked；回归时不进入模态循环，真实入口在独立用例中检查。
    QObject::disconnect(sprout, SIGNAL(clicked(bool)), &window, nullptr);
    QSignalSpy clicks(sprout, &QAbstractButton::clicked);
    auto drag = [&](const QPoint &local, const QPoint &distance)
    {
        const QPoint destination = sprout->mapToGlobal(local) + distance;
        QTest::mousePress(sprout, Qt::LeftButton, Qt::NoModifier, local);
        moveSproutPointer(sprout, destination);
        QTest::mouseRelease(sprout, Qt::LeftButton, Qt::NoModifier,
                            sprout->mapFromGlobal(destination));
    };
    const QSize original = sprout->size();
    QCOMPARE(original.height(), 80);
    QTest::mouseClick(sprout, Qt::LeftButton, Qt::NoModifier,
                      sprout->rect().bottomRight() - QPoint(4, 4));
    QVERIFY(!settings.contains(sizeKey));
    // 靠右下边缘时也能向窗口内拉大，两个手柄都使用普通左键。
    drag(QPoint(5, 5), QPoint(-36, -36));
    QVERIFY(sprout->height() > original.height());
    QVERIFY(window.rect().contains(sprout->geometry()));
    const auto center = sprout->rect().center();
    drag(center, window.rect().center() - sprout->mapTo(&window, center));
    const int beforeSize = settings.value(sizeKey).toInt();
    QCOMPARE(beforeSize, sprout->height());
    const auto handle = sprout->rect().bottomRight() - QPoint(4, 4);
    const auto end = sprout->mapToGlobal(handle) + QPoint(400, 400);
    QTest::mousePress(sprout, Qt::LeftButton, Qt::NoModifier, handle);
    moveSproutPointer(sprout, end);
    QCOMPARE(sprout->height(), 160);
    QVERIFY(qAbs(sprout->width() * original.height() - original.width() * sprout->height()) <=
            original.height());
    QCOMPARE(settings.value(sizeKey).toInt(), beforeSize);
    QTest::mouseRelease(sprout, Qt::LeftButton, Qt::NoModifier, sprout->mapFromGlobal(end));
    QCOMPARE(settings.value(sizeKey).toInt(), 160);
    QVERIFY(captureSprout(&window, QStringLiteral("06-缩放后")));

    const auto enlarged = sprout->geometry();
    MainWindow reopened;
    reopened.resize(window.size());
    reopened.show();
    auto *other = reopened.findChild<QAbstractButton *>("sproutCompanion");
    QVERIFY(other);
    QCOMPARE(other->size(), enlarged.size());
    QTRY_VERIFY((other->pos() - enlarged.topLeft()).manhattanLength() <= 3);
    drag(sprout->rect().bottomRight() - QPoint(4, 4), QPoint(-400, -400));
    QCOMPARE(sprout->height(), 48);
    QCOMPARE(settings.value(sizeKey).toInt(), 48);
    QCOMPARE(clicks.count(), 0);
    QCOMPARE(doc->sessionRevision(), revision);
    QVERIFY(!doc->isModified());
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
    auto *doc = window.findChild<ProjectDocument *>();
    QVERIFY(doc);
    const auto revision = doc->sessionRevision();
    QSignalSpy clicks(sprout, &QAbstractButton::clicked);
    for (const bool closePet : {false, true})
    {
        if (closePet)
        {
            window.showHomePage();
            QVERIFY(settings->isEnabled());
            QVERIFY(sprout->isVisible());
        }
        const auto point = sprout->rect().center();
        if (closePet)
            QTest::mouseClick(sprout, Qt::RightButton, Qt::NoModifier, point);
        else
        {
            QContextMenuEvent context(QContextMenuEvent::Mouse, point, sprout->mapToGlobal(point));
            QCoreApplication::sendEvent(sprout, &context);
        }
        QTRY_VERIFY(QApplication::activePopupWidget());
        auto *menu = qobject_cast<QMenu *>(QApplication::activePopupWidget());
        QVERIFY(menu);
        const auto dismiss = qScopeGuard([menu] { menu->close(); });
        QCOMPARE(menu->objectName(), QStringLiteral("sproutContextMenu"));
        auto *action = menu->findChild<QAction *>("closeSprout");
        QVERIFY(action && action->isEnabled());
        QVERIFY(captureSprout(menu, QStringLiteral("07-右键菜单")));
        if (closePet)
            QTest::mouseClick(menu, Qt::LeftButton, Qt::NoModifier,
                              menu->actionGeometry(action).center());
        else
            QTest::keyClick(menu, Qt::Key_Escape);
        QCOMPARE(sprout->isVisible(), !closePet);
        QCOMPARE(AppearanceService::read().sproutVisible, !closePet);
    }
    MainWindow reopened;
    reopened.show();
    auto *other = reopened.findChild<QAbstractButton *>("sproutCompanion");
    auto *ai = reopened.findChild<QAction *>("showAiWorkspace");
    QVERIFY(other && !other->isVisible());
    QVERIFY(ai && ai->isEnabled());
    // 右键关闭后，从设置找回；取消时保持隐藏。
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
                QVERIFY(option && buttons && !option->isChecked());
                option->setChecked(true);
                buttons->button(save ? QDialogButtonBox::Save : QDialogButtonBox::Cancel)->click();
            });
        settings->trigger();
        QCOMPARE(sprout->isVisible(), save);
    }
    QVERIFY(AppearanceService::read().sproutVisible);
    QCOMPARE(clicks.count(), 0);
    QCOMPARE(doc->sessionRevision(), revision);
    QVERIFY(!doc->isModified());
}

void TstUi::sproutPositionAndSizeMenuOnHome()
{
    const auto restore = isolateSproutGeometryAndMotion();
    MainWindow window;
    window.resize(1000, 680);
    window.show();
    window.showHomePage();
    auto *sprout = window.findChild<QAbstractButton *>("sproutCompanion");
    auto *resume = window.findChild<QPushButton *>("homeContinue");
    auto *doc = window.findChild<ProjectDocument *>();
    QVERIFY(sprout && sprout->isVisible() && resume && resume->isVisible() && doc);
    const auto revision = doc->sessionRevision();
    QSignalSpy clicks(sprout, &QAbstractButton::clicked);
    const std::array<std::pair<const char *, QPoint>, 4> corners{{{"sproutTopLeft", {0, 0}},
                                                                  {"sproutBottomLeft", {0, 1}},
                                                                  {"sproutBottomRight", {1, 1}},
                                                                  {"sproutTopRight", {1, 0}}}};
    for (const auto &[action, corner] : corners)
    {
        chooseSproutAction(sprout, action, "sproutPositionMenu");
        const auto room = window.size() - sprout->size();
        QCOMPARE(sprout->pos(), QPoint(corner.x() * room.width(), corner.y() * room.height()));
    }
    const std::array<std::pair<const char *, int>, 3> sizes{
        {{"sproutSizeSmall", 56}, {"sproutSizeStandard", 80}, {"sproutSizeLarge", 128}}};
    for (const auto &[action, height] : sizes)
    {
        chooseSproutAction(sprout, action, "sproutSizeMenu");
        QCOMPARE(sprout->height(), height);
        QCOMPARE(sprout->geometry().topRight(), window.rect().topRight());
    }
    MainWindow reopened;
    reopened.resize(window.size());
    reopened.show();
    auto *other = reopened.findChild<QAbstractButton *>("sproutCompanion");
    QVERIFY(other);
    QTRY_COMPARE(other->geometry(), sprout->geometry());
    QVERIFY(resume->isVisible());
    QCOMPARE(clicks.count(), 0);
    QCOMPARE(doc->sessionRevision(), revision);
    QVERIFY(!doc->isModified());
}

void TstUi::sproutArrowKeysMoveWithinWindow()
{
    const auto restore = isolateSproutGeometryAndMotion();
    QSettings().setValue("appearance/sproutPosition", QPointF(0, 0));
    MainWindow window;
    window.show();
    auto *sprout = window.findChild<QAbstractButton *>("sproutCompanion");
    auto *doc = window.findChild<ProjectDocument *>();
    QVERIFY(sprout && doc);
    const auto revision = doc->sessionRevision();
    QSignalSpy clicks(sprout, &QAbstractButton::clicked);
    sprout->setFocus(Qt::TabFocusReason);
    QTRY_VERIFY(sprout->hasFocus());
    QTest::keyClick(sprout, Qt::Key_Left);
    QTest::keyClick(sprout, Qt::Key_Up);
    QCOMPARE(sprout->pos(), QPoint(0, 0));
    QTest::keyClick(sprout, Qt::Key_Right);
    QTest::keyClick(sprout, Qt::Key_Down);
    QCOMPARE(sprout->pos(), QPoint(8, 8));
    QTest::keyClick(sprout, Qt::Key_Left);
    QCOMPARE(sprout->pos(), QPoint(0, 8));
    MainWindow reopened;
    reopened.resize(window.size());
    reopened.show();
    auto *other = reopened.findChild<QAbstractButton *>("sproutCompanion");
    QVERIFY(other);
    QTRY_COMPARE(other->pos(), sprout->pos());
    QCOMPARE(clicks.count(), 0);
    QCOMPARE(doc->sessionRevision(), revision);
}

void TstUi::sproutPausedMotionSurvivesReopen()
{
    const auto restore = isolateSproutGeometryAndMotion();
    MainWindow window;
    window.showHomePage();
    window.show();
    auto *sprout = window.findChild<QAbstractButton *>("sproutCompanion");
    QVERIFY(sprout);
    chooseSproutAction(sprout, "sproutPauseMotion");
    MainWindow reopened;
    reopened.show();
    auto *other = reopened.findChild<QAbstractButton *>("sproutCompanion");
    QVERIFY(other && other->isVisible());
    auto *pause = other->findChild<QAction *>("sproutPauseMotion");
    QVERIFY(pause && pause->isCheckable() && pause->isChecked());
    QCoreApplication::processEvents();
    const QImage still = other->grab().toImage();
    // 跨越多个待机帧，确认暂停实际冻结角色，恢复后图像重新变化。
    QTest::qWait(250);
    QCOMPARE(other->grab().toImage(), still);
    chooseSproutAction(other, "sproutPauseMotion");
    QVERIFY(!pause->isChecked());
    QCoreApplication::processEvents();
    const QImage firstFrame = other->grab().toImage();
    QTRY_VERIFY_WITH_TIMEOUT(other->grab().toImage() != firstFrame, 2000);
}

void TstUi::sproutTransparentAreaPassesClicks_data()
{
    QTest::addColumn<int>("height");
    QTest::newRow("minimum") << 48;
    QTest::newRow("standard") << 80;
    QTest::newRow("maximum") << 160;
}

void TstUi::sproutTransparentAreaPassesClicks()
{
    QFETCH(int, height);
    const auto restore = isolateSproutGeometryAndMotion();
    QSettings settings;
    settings.setValue("appearance/sproutHeight", height);
    settings.setValue("appearance/sproutPosition", QPointF(0.5, 0.5));
    MainWindow window;
    window.show();
    auto *sprout = window.findChild<QAbstractButton *>("sproutCompanion");
    QVERIFY(sprout && window.windowHandle());
    QObject::disconnect(sprout, SIGNAL(clicked(bool)), &window, nullptr);
    QPushButton underneath(QStringLiteral("测试按钮"), &window);
    underneath.setGeometry(sprout->geometry());
    underneath.show();
    underneath.stackUnder(sprout);
    QSignalSpy buttonClicks(&underneath, &QPushButton::clicked);
    QSignalSpy sproutClicks(sprout, &QAbstractButton::clicked);
    const auto edge = sprout->mapTo(&window, QPoint(1, sprout->height() / 2));
    const auto body = sprout->mapTo(&window, sprout->rect().center());
    const auto handle = sprout->mapTo(&window, sprout->rect().bottomRight() - QPoint(4, 4));
    QCOMPARE(window.childAt(edge), &underneath);
    QCOMPARE(window.childAt(body), sprout);
    QCOMPARE(window.childAt(handle), sprout);
    // 从顶层窗口注入点击，由 Qt 自己决定接收者，避免直接点指定控件掩盖穿透缺陷。
    QTest::mouseClick(window.windowHandle(), Qt::LeftButton, Qt::NoModifier, edge);
    QCOMPARE(buttonClicks.count(), 1);
    QCOMPARE(sproutClicks.count(), 0);
    QTest::mouseClick(window.windowHandle(), Qt::LeftButton, Qt::NoModifier, body);
    QCOMPARE(sproutClicks.count(), 1);
    QCOMPARE(buttonClicks.count(), 1);
}
