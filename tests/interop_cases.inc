void TstUi::thousandNodeCanvasReusesGraphics()
{
    auto project = canvasProject(27, 36);
    const auto &tree = std::get<TreeSheet>(project.sheets.first());
    QCOMPARE(tree.nodes.size(), Limits::kMaxNodes);
    QVERIFY(ProjectValidator::validate(project).isEmpty());
    MainWindow window;
    window.resize(800, 640);
    window.show();
    QApplication::processEvents();
    QElapsedTimer timer;
    timer.start();
    loadEditorFixture(window, project);
    auto *view = window.findChild<QGraphicsView *>("topicPreview");
    auto before = canvasNodes(view);
    QCOMPARE(before.size(), Limits::kMaxNodes);
    const auto loadedMs = timer.restart();
    QVERIFY(window.renameRootTo(QStringLiteral("复核节点复用")));
    const auto editedMs = timer.elapsed();
    const auto after = canvasNodes(view);
    QCOMPARE(after.size(), before.size());
    for (auto it = after.cbegin(); it != after.cend(); ++it)
        if (it.key() != tree.rootId)
            QCOMPARE(it.value(), before.value(it.key()));
    qInfo() << QStringLiteral("一千节点打开、单标题更新耗时（毫秒）") << loadedMs << editedMs;
    window.findChild<QAction *>("fitTopic")->trigger();
    QVERIFY(view->transform().m11() >= .75);
    QTemporaryDir temp;
    const auto path = temp.filePath("over-limit.opml");
    QFile sample(path);
    QVERIFY(sample.open(QIODevice::WriteOnly));
    sample.write("<opml version='2.0'><body><outline text='root'>");
    for (int n = 0; n < Limits::kMaxNodes; ++n)
        sample.write("<outline text='topic'/>");
    sample.write("</outline></body></opml>");
    sample.close();
    const auto rejected = MindMapImport::load(path);
    QVERIFY(std::holds_alternative<AppError>(rejected));
    QVERIFY(std::get<AppError>(rejected).message.contains(QString::number(Limits::kMaxNodes)));
}

void TstUi::foldedXMindCanBeExpandedFromCanvas()
{
    MainWindow window;
    window.resize(1280, 800);
    window.show();
    QVERIFY(window.openFile(QFINDTESTDATA("fixtures/import/modern.xmind")));
    auto *report = window.findChild<QDialog *>("mapImportReport");
    QVERIFY(report);
    QVERIFY(report->findChild<QLabel *>()->text().contains(QStringLiteral("浮动主题")));
    const auto capture = qEnvironmentVariable("LINGYA_H060_CAPTURE_DIR");
    if (!capture.isEmpty())
        QVERIFY(report->grab().save(QDir(capture).filePath("导入报告.png")));
    report->accept();
    auto *view = window.findChild<QGraphicsView *>("topicPreview");
    auto *doc = window.findChild<ProjectDocument *>();
    auto *history = window.findChild<CommandService *>();
    const auto &tree = std::get<TreeSheet>(doc->project().sheets.first());
    ID parent, child;
    for (const auto &n : tree.nodes)
    {
        if (n.title == QStringLiteral("资料整理"))
            parent = n.id;
        if (n.title == QStringLiteral("中文细节"))
            child = n.id;
    }
    QVERIFY(!child.isEmpty() && !parent.isEmpty());
    QVERIFY(!canvasNodes(view).contains(child));
    auto *node = canvasNodes(view).value(parent);
    QVERIFY(node);
    QGraphicsItem *handle = nullptr;
    for (auto *item : node->childItems())
        if (item->data(NodeItem::kFoldRole).isValid())
            handle = item;
    QVERIFY(handle);
    view->centerOn(handle);
    QTest::mouseClick(view->viewport(), Qt::LeftButton, {},
                      view->mapFromScene(handle->sceneBoundingRect().center()));
    QTRY_VERIFY(canvasNodes(view).contains(child));
    QVERIFY(canvasNodes(view).value(parent) == node);
    if (!capture.isEmpty())
    {
        window.findChild<QAction *>("fitTopic")->trigger();
        QVERIFY(window.grab().save(QDir(capture).filePath("展开导入分支.png")));
    }
    history->undo();
    QVERIFY(!canvasNodes(view).contains(child));
    history->redo();
    QVERIFY(canvasNodes(view).contains(child));
    view->setFocus();
    QTest::keyClick(view, Qt::Key_Slash, Qt::ControlModifier);
    QTRY_VERIFY(!canvasNodes(view).contains(child));
    QTemporaryDir dir;
    const auto file = dir.filePath("roundtrip.lingya");
    QVERIFY(window.saveProjectTo(file));
    MainWindow reopened;
    QVERIFY(reopened.openFile(file));
    const auto &saved =
        std::get<TreeSheet>(reopened.findChild<ProjectDocument *>()->project().sheets.first());
    QVERIFY(saved.nodes[parent].collapsed);
    const auto revision = doc->sessionRevision();
    const bool native = QCoreApplication::testAttribute(Qt::AA_DontUseNativeDialogs);
    QCoreApplication::setAttribute(Qt::AA_DontUseNativeDialogs);
    const auto restorePicker = qScopeGuard(
        [native] { QCoreApplication::setAttribute(Qt::AA_DontUseNativeDialogs, native); });
    const auto svgPath = dir.filePath("expanded.svg");
    QTimer::singleShot(
        0, &window,
        [&]
        {
            auto *dialog = window.findChild<QDialog *>("exportDialog");
            if (!dialog)
                return;
            const auto close = qScopeGuard([&] { dialog->reject(); });
            auto *expand = dialog->findChild<QCheckBox *>("exportExpandAll");
            QVERIFY(expand && !expand->isHidden());
            auto *info = dialog->findChild<QLabel *>("exportInfo");
            const auto before = info->text();
            expand->setChecked(true);
            QVERIFY(info->text() != before);
            dialog->findChild<QComboBox *>("exportFormat")->setCurrentIndex(4);
            QVERIFY(dialog->findChild<QDoubleSpinBox *>("exportScale")->isHidden());
            QTimer::singleShot(
                0, dialog,
                [&]
                {
                    auto *picker = qobject_cast<QFileDialog *>(QApplication::activeModalWidget());
                    QVERIFY(picker);
                    picker->selectFile(svgPath);
                    QVERIFY(QMetaObject::invokeMethod(picker, "accept", Qt::DirectConnection));
                });
            dialog->findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Save)->click();
        });
    window.findChild<QAction *>("exportSheet")->trigger();
    QFile exported(svgPath);
    QVERIFY(exported.open(QIODevice::ReadOnly));
    const auto svg = exported.readAll();
    QVERIFY(svg.contains(QStringLiteral("中文细节").toUtf8()));
    QCOMPARE(doc->sessionRevision(), revision);
    QVERIFY(!canvasNodes(view).contains(child));
}

void TstUi::flowBoxSelectsNodes()
{
    Project project = ProjectFactory::createMindmap(QStringLiteral("流程框选"));
    auto sheet = std::get<FlowSheet>(
        std::get<Sheet>(ProjectFactory::createSheet("flowchart", QStringLiteral("流程"))));
    for (int i = 0; i < 2; ++i)
    {
        FlowNode node;
        node.id = canvasId(QStringLiteral("select-flow-%1").arg(i));
        node.title = QStringLiteral("步骤");
        node.position = QPointF(i * 175, 0);
        sheet.nodes.insert(node.id, node);
    }
    project.sheets = {sheet};
    project.activeSheetId = sheet.id;
    MainWindow window;
    window.resize(1280, 800);
    window.show();
    loadEditorFixture(window, project);
    auto *view = window.findChild<QGraphicsView *>("topicPreview");
    window.findChild<QAction *>("fitTopic")->trigger();
    QRect bounds;
    for (auto *node : canvasNodes(view))
        bounds = bounds.united(view->mapFromScene(node->sceneBoundingRect()).boundingRect());
    mouseDrag(view->viewport(), bounds.topLeft() - QPoint(8, 12),
              bounds.bottomRight() + QPoint(8, 12));
    for (auto *node : canvasNodes(view))
        QVERIFY(node->isSelected());
    auto *doc = window.findChild<ProjectDocument *>();
    const auto revision = doc->sessionRevision();
    auto *shape = window.findChild<QComboBox *>("inlineShape");
    const int row = shape->findData("hexagon");
    QVERIFY(row >= 0);
    shape->setCurrentIndex(row);
    QCOMPARE(doc->sessionRevision(), revision + 1);
    for (const auto &n : std::get<FlowSheet>(doc->project().sheets.first()).nodes)
        QCOMPARE(n.style.shape.value_or(QString()), QString("hexagon"));
    window.findChild<CommandService *>()->undo();
    for (const auto &n : std::get<FlowSheet>(doc->project().sheets.first()).nodes)
        QVERIFY(!n.style.shape);
}

void TstUi::importExternalMapRoundTrip_data()
{
    QTest::addColumn<QString>("fileName");
    QTest::addColumn<QString>("title");
    QTest::addColumn<int>("sheets");
    QTest::newRow("XMind") << QStringLiteral("modern.xmind") << QStringLiteral("课程设计") << 2;
    QTest::newRow("OPML") << QStringLiteral("outline.opml") << QStringLiteral("学习计划") << 1;
    QTest::newRow("FreeMind") << QStringLiteral("mind.mm") << QStringLiteral("章节 复习") << 1;
}

void TstUi::importExternalMapRoundTrip()
{
    QFETCH(QString, fileName);
    QFETCH(QString, title);
    QFETCH(int, sheets);
    const bool nativeDialog = QCoreApplication::testAttribute(Qt::AA_DontUseNativeDialogs);
    QCoreApplication::setAttribute(Qt::AA_DontUseNativeDialogs);
    const auto restoreDialogs =
        qScopeGuard([nativeDialog]
                    { QCoreApplication::setAttribute(Qt::AA_DontUseNativeDialogs, nativeDialog); });
    QTemporaryDir files;
    QVERIFY(files.isValid());
    const auto original = QFINDTESTDATA(QStringLiteral("fixtures/import/") + fileName);
    QVERIFY(!original.isEmpty());
    const auto path = files.filePath(fileName);
    QVERIFY(QFile::copy(original, path));
    const auto source = FileService::stamp(path);

    MainWindow window;
    auto *document = window.findChild<ProjectDocument *>();
    window.show();
    QVERIFY(window.renameRootTo(QStringLiteral("旧工程未保存的编辑")));
    const auto before = ProjectJson::toJson(document->project());
    answerDeletion(QStringLiteral("取消"));
    QVERIFY(!window.openFile(path));
    QCOMPARE(ProjectJson::toJson(document->project()), before);

    document->setClean();
    window.showHomePage();
    auto *action = window.findChild<QAction *>("importMindMap");
    QVERIFY(action && action->isEnabled());
    QElapsedTimer chooserTime;
    chooserTime.start();
    QTimer responder;
    responder.setInterval(20);
    connect(&responder, &QTimer::timeout, &window,
            [&]
            {
                auto *dialog = qobject_cast<QFileDialog *>(QApplication::activeModalWidget());
                if (!dialog)
                {
                    return;
                }
                if (chooserTime.elapsed() > 8000)
                {
                    responder.stop();
                    dialog->reject();
                    QFAIL("文件选择器未能选中导入样例");
                }
                // 和用户输入完整路径一样使用文件名框，不依赖异步目录树的当前选择。
                auto *name = dialog->findChild<QLineEdit *>("fileNameEdit");
                if (!name)
                    return;
                name->setText(QDir::toNativeSeparators(path));
                QMetaObject::invokeMethod(dialog, "accept", Qt::DirectConnection);
            });
    responder.start();
    action->trigger();
    responder.stop();
    QCOMPARE(window.currentRootTitle(), title);
    QCOMPARE(document->project().sheets.size(), sheets);
    QVERIFY(document->isModified());
    QVERIFY(!window.findChild<CommandService *>()->canUndo());
    const auto target = files.filePath("imported.lingya");
    const auto imported = ProjectJson::toJson(document->project());
    QVERIFY(window.saveProjectTo(target));
    QCOMPARE(std::get<FileService::FileStamp>(FileService::stamp(path)).sha256,
             std::get<FileService::FileStamp>(source).sha256);
    MainWindow reopened;
    QVERIFY(reopened.openFile(target));
    QCOMPARE(ProjectJson::toJson(reopened.findChild<ProjectDocument *>()->project()), imported);
    const auto capture = qEnvironmentVariable("LINGYA_H059_CAPTURE_DIR");
    if (!capture.isEmpty())
        QVERIFY(window.grab().save(QDir(capture).filePath(fileName + ".png")));
}

void TstUi::svgExportFromEditor()
{
    const bool native = QCoreApplication::testAttribute(Qt::AA_DontUseNativeDialogs);
    QCoreApplication::setAttribute(Qt::AA_DontUseNativeDialogs);
    const auto restore = qScopeGuard(
        [native] { QCoreApplication::setAttribute(Qt::AA_DontUseNativeDialogs, native); });
    QTemporaryDir files;
    QVERIFY(files.isValid());
    const auto capture = qEnvironmentVariable("LINGYA_H059_CAPTURE_DIR");
    const auto path =
        QDir(capture.isEmpty() ? files.path() : capture).filePath(QStringLiteral("工作表.svg"));
    MainWindow window;
    window.show();
    loadEditorFixture(window, canvasProject(2, 1));
    auto *document = window.findChild<ProjectDocument *>();
    const auto before = ProjectJson::toJson(document->project());
    const auto revision = document->sessionRevision();
    QSignalSpy changes(document, &ProjectDocument::changed);
    QTimer::singleShot(
        0, &window,
        [&]
        {
            auto *dialog = window.findChild<QDialog *>("exportDialog");
            QVERIFY(dialog);
            const auto close = qScopeGuard([&] { dialog->reject(); });
            auto *formats = dialog->findChild<QComboBox *>("exportFormat");
            const int index = formats->findData("svg");
            QVERIFY(index >= 0);
            formats->setCurrentIndex(index);
            QVERIFY(dialog->findChild<QLabel *>("exportInfo")->text().contains("SVG"));
            if (!capture.isEmpty())
                QVERIFY(dialog->grab().save(QDir(capture).filePath("SVG导出.png")));
            QTimer::singleShot(
                0, dialog,
                [&]
                {
                    auto *picker = qobject_cast<QFileDialog *>(QApplication::activeModalWidget());
                    QVERIFY(picker);
                    picker->selectFile(path);
                    QVERIFY(QMetaObject::invokeMethod(picker, "accept", Qt::DirectConnection));
                    if (picker->isVisible())
                        picker->reject();
                });
            dialog->findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Save)->click();
        });
    window.findChild<QAction *>("exportSheet")->trigger();
    QFile file(path);
    QVERIFY(file.open(QIODevice::ReadOnly));
    const auto bytes = file.readAll();
    QVERIFY(bytes.contains("<svg"));
    QVERIFY(bytes.contains("<path"));
    QCOMPARE(changes.count(), 0);
    QCOMPARE(document->sessionRevision(), revision);
    QCOMPARE(ProjectJson::toJson(document->project()), before);
}

void TstUi::searchReplaceEditorWorkflow()
{
    auto project = canvasProject(2, 0);
    auto &tree = std::get<TreeSheet>(project.sheets.first());
    const auto id = tree.rootId;
    tree.nodes[id].title = QStringLiteral("阶段：旧设计");
    tree.nodes[id].note = QStringLiteral("复习旧设计");
    for (auto &node : tree.nodes)
        if (node.id != id)
            node.title = QStringLiteral("旧设计分支");
    auto another =
        std::get<TreeSheet>(ProjectFactory::createMindmap(QStringLiteral("对照")).sheets.first());
    another.nodes[another.rootId].title = QStringLiteral("另表旧设计");
    project.sheets.append(another);
    MainWindow window;
    window.show();
    loadEditorFixture(window, project);
    auto *document = window.findChild<ProjectDocument *>();
    const auto before = ProjectJson::toJson(document->project());
    const auto revision = document->sessionRevision();
    const auto capture = qEnvironmentVariable("LINGYA_H059_CAPTURE_DIR");
    QTimer::singleShot(
        0, &window,
        [&]
        {
            auto *dialog = window.findChild<QDialog *>("projectSearch");
            QVERIFY(dialog);
            const auto close = qScopeGuard([&] { dialog->reject(); });
            auto *query = dialog->findChild<QLineEdit *>("searchQuery");
            auto *replacement = dialog->findChild<QLineEdit *>("searchReplacement");
            auto *list = dialog->findChild<QListWidget *>("searchResults");
            auto *all = dialog->findChild<QPushButton *>("replaceAllSearchResults");
            auto *selected = dialog->findChild<QPushButton *>("replaceSearchSelection");
            QVERIFY(query && replacement && list && all && selected);
            auto *previous = dialog->findChild<QPushButton *>("previousSearchResult");
            auto *next = dialog->findChild<QPushButton *>("nextSearchResult");
            auto *count = dialog->findChild<QLabel *>("searchResultCount");
            QVERIFY(previous && next && count);
            QVERIFY(!previous->isEnabled() && !next->isEnabled() && !all->isEnabled());
            query->setText(QStringLiteral("旧设计"));
            replacement->setText(QStringLiteral("新方案"));
            QCOMPARE(list->count(), 4);
            auto *scope = dialog->findChild<QCheckBox *>("searchCurrentSheet");
            QVERIFY(scope);
            scope->setChecked(true);
            QCOMPARE(list->count(), 3);
            QCOMPARE(count->text(), QStringLiteral("第 1 / 3 条"));
            previous->click();
            QCOMPARE(list->currentRow(), 2);
            QCOMPARE(count->text(), QStringLiteral("第 3 / 3 条"));
            query->setFocus();
            QTRY_VERIFY(query->hasFocus());
            QTest::keyClick(dialog->windowHandle(), Qt::Key_F3);
            QCOMPARE(list->currentRow(), 0);
            QTest::keyClick(dialog->windowHandle(), Qt::Key_F3, Qt::ShiftModifier);
            QCOMPARE(list->currentRow(), 2);
            next->click();
            QCOMPARE(list->currentRow(), 0);
            QCOMPARE(document->sessionRevision(), revision);
            QVERIFY(!window.findChild<CommandService *>()->canUndo());
            query->setText(QStringLiteral("阶段"));
            QCOMPARE(list->count(), 1);
            QVERIFY(!next->isEnabled() && !previous->isEnabled());
            query->setText(QStringLiteral("不存在的搜索内容"));
            QCOMPARE(list->count(), 0);
            QVERIFY(!next->isEnabled() && !previous->isEnabled());
            QVERIFY(count->text().contains(QStringLiteral("没有找到")));
            query->setText(QStringLiteral("旧设计"));
            bool both = false;
            QSet<QString> distinctLabels;
            for (int i = 0; i < list->count(); ++i)
            {
                const auto *item = list->item(i);
                distinctLabels.insert(item->text());
                QVERIFY(item->data(Qt::UserRole).toString().contains("<b "));
                both |= item->text().startsWith(QStringLiteral("标题、备注"));
            }
            QVERIFY(both);
            QCOMPARE(distinctLabels.size(), list->count());
            if (!capture.isEmpty())
                QVERIFY(dialog->grab().save(QDir(capture).filePath("查找和替换.png")));
            answerDeletion(QStringLiteral("取消"));
            all->click();
            QCOMPARE(ProjectJson::toJson(document->project()), before);
            QCOMPARE(document->sessionRevision(), revision);
            answerDeletion(QStringLiteral("全部替换"));
            all->click();
            QCOMPARE(document->sessionRevision(), revision + 1);
            QCOMPARE(list->count(), 0);
            QCOMPARE(
                std::get<TreeSheet>(document->project().sheets.last()).nodes[another.rootId].title,
                QStringLiteral("另表旧设计"));
            QCOMPARE(std::get<TreeSheet>(document->project().sheets.first()).nodes.value(id).note,
                     QStringLiteral("复习新方案"));
            auto *commands = window.findChild<CommandService *>();
            commands->undo();
            QCOMPARE(ProjectJson::toJson(document->project()), before);
            QVERIFY(!commands->canUndo());
            for (int row = 0; row < list->count(); ++row)
                if (list->item(row)->text().contains(QStringLiteral("阶段：旧设计")))
                    list->setCurrentRow(row);
            selected->click();
            QCOMPARE(list->count(), 2);
            QCOMPARE(window.currentRootTitle(), QStringLiteral("阶段：新方案"));
        });
    window.findChild<QAction *>("showSearch")->trigger();
    QCOMPARE(window.currentRootTitle(), QStringLiteral("阶段：新方案"));
}

void TstUi::presentationScreenSeparation()
{
    auto project = canvasProject(2, 1);
    const auto &tree = std::get<TreeSheet>(project.sheets.first());
    auto route = PresentationController::defaultRoute(tree);
    route.steps[0].speakerNote = QStringLiteral("演讲者私有备注：请先提问");
    route.steps[1].speakerNote = QStringLiteral("第二步只在演讲者屏显示");
    project.routes.append(route);
    const auto displays = QGuiApplication::screens();
    QVERIFY(!displays.isEmpty());
    MainWindow window;
    window.resize(1040, 720);
    window.move(displays.first()->geometry().topLeft() + QPoint(48, 48));
    window.show();
    loadEditorFixture(window, project);
    auto *document = window.findChild<ProjectDocument *>();
    auto *editor = window.findChild<QGraphicsView *>("topicPreview");
    const auto before = ProjectJson::toJson(document->project());
    const auto transform = editor->transform();
    const auto revision = document->sessionRevision();
    QSignalSpy changes(document, &ProjectDocument::changed);
    bool played = false;
    QTimer::singleShot(
        0, &window,
        [&]
        {
            auto *routes = window.findChild<QDialog *>("presentationRoutes");
            QVERIFY(routes);
            const auto close = qScopeGuard([&] { routes->reject(); });
            auto *output = routes->findChild<QComboBox *>("presentationOutput");
            QVERIFY(output);
            QCOMPARE(output->count(), displays.size());
            if (displays.size() == 1)
            {
                QCOMPARE(output->currentText(), QStringLiteral("单屏讲解"));
                QVERIFY(!output->isEnabled());
                return;
            }
            auto *presenterScreen = routes->screen();
            output->setCurrentIndex(1);
            routes->findChild<QComboBox *>("presentationRouteChoice")->setCurrentIndex(1);
            QTimer::singleShot(
                0, &window,
                [&, presenterScreen]
                {
                    auto *player = window.findChild<QDialog *>("presentationPlayer");
                    QVERIFY(player && player->isVisible());
                    const auto exit = qScopeGuard([&] { player->reject(); });
                    auto *audience = window.findChild<QDialog *>("presentationAudience");
                    QVERIFY(audience && audience->isVisible());
                    QCOMPARE(player->screen(), presenterScreen);
                    QVERIFY(audience->screen() != presenterScreen);
                    QVERIFY(player->isFullScreen());
                    QVERIFY(audience->isFullScreen());
                    QVERIFY(presenterScreen->geometry().contains(player->geometry().center()));
                    QVERIFY(audience->screen()->geometry().contains(audience->geometry().center()));
                    QVERIFY(audience->findChildren<QLabel *>().isEmpty());
                    QVERIFY(audience->findChildren<QAbstractButton *>().isEmpty());
                    QVERIFY(audience->findChildren<QComboBox *>().isEmpty());
                    auto *directory = player->findChild<QComboBox *>("presentationStepDirectory");
                    QVERIFY(directory && directory->isVisible());
                    QTest::keyClick(player, Qt::Key_End);
                    QCOMPARE(directory->currentIndex(), directory->count() - 1);
                    QTest::keyClick(player, Qt::Key_Home);
                    QCOMPARE(directory->currentIndex(), 0);
                    auto *view = audience->findChild<QGraphicsView *>("presentationAudienceCanvas");
                    QVERIFY(view);
                    QCOMPARE(view->horizontalScrollBarPolicy(), Qt::ScrollBarAlwaysOff);
                    QCOMPARE(view->verticalScrollBarPolicy(), Qt::ScrollBarAlwaysOff);
                    const auto note = player->findChild<QLabel *>("presentationVisibleNote");
                    const auto next = player->findChild<QLabel *>("presentationFollowing");
                    const auto timer = player->findChild<QLabel *>("presentationTime");
                    QVERIFY(note && next);
                    QVERIFY(timer && !timer->text().isEmpty());
                    QCOMPARE(note->text(), route.steps[0].speakerNote);
                    QVERIFY(note->isVisible());
                    QCOMPARE(next->text(), QStringLiteral("下一步  ·  %1")
                                               .arg(tree.nodes.value(route.steps[1].nodeId).title));
                    QTest::qWait(20);
                    const auto initialAudience = view->grab().toImage();
                    QTest::keyClick(player, Qt::Key_Right);
                    QCOMPARE(note->text(), route.steps[1].speakerNote);
                    QVERIFY(view->grab().toImage() != initialAudience);
                    auto *pause = player->findChild<QPushButton *>("presentationPause");
                    QTest::keyClick(player, Qt::Key_Space);
                    QCOMPARE(pause->text(), QStringLiteral("继续计时"));
                    const auto capture = qEnvironmentVariable("LINGYA_H059_CAPTURE_DIR");
                    if (!capture.isEmpty())
                    {
                        QVERIFY(player->grab().save(QDir(capture).filePath("演讲者屏.png")));
                        QVERIFY(audience->grab().save(QDir(capture).filePath("观众屏.png")));
                    }
                    QTest::keyClick(player, Qt::Key_Right);
                    QCOMPARE(next->text(), QStringLiteral("已到最后一步"));
                    QTest::keyClick(player, Qt::Key_Escape);
                    QVERIFY(!player->isVisible());
                    QVERIFY(!audience->isVisible());
                    played = true;
                });
            routes->findChild<QPushButton *>("playPresentation")->click();
        });
    window.findChild<QAction *>("managePresentation")->trigger();
    QCOMPARE(played, displays.size() > 1);
    QCOMPARE(changes.count(), 0);
    QCOMPARE(document->sessionRevision(), revision);
    QCOMPARE(ProjectJson::toJson(document->project()), before);
    QCOMPARE(editor->transform(), transform);
}
