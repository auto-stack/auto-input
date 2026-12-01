#![cfg_attr(not(debug_assertions), windows_subsystem = "windows")]

use std::ffi::OsStr;
use std::path::{Path, PathBuf};
use std::time::Duration;

use ace_core::source::packages::PackageModuleInput;
use auto_tool_execution::{ExecutionSpec, ExitKind};
use auto_ui_runtime::ui::ace_node_desktop::{
    ensure_ui980_provider, install_bridge, with_bridge, AceNodeDesktopWindow, NodeDesktopBridge,
    NodeDesktopMsg, StepOutcome,
};
use auto_ui_runtime::ui::ace_state_bridge::AceStateValue::{self, Int, Str};
use auto_ui_runtime::ui::component::Component;
use auto_ui_runtime::ComponentIced;
use iced::{Element, Subscription, Task};
use serde::Deserialize;

const PAGE_SIZE: usize = 12;

#[derive(Clone, Debug)]
enum Message {
    Tick,
    View(NodeDesktopMsg),
    FocusNext(bool),
    CloseRequested,
    Finished(Request, Response),
}

#[derive(Clone, Debug, Deserialize)]
struct List {
    version: u32,
    directory: String,
    revision: String,
    entries: Vec<Phrase>,
}

#[derive(Clone, Debug, Deserialize)]
struct Phrase {
    code: String,
    text: String,
    weight: u32,
}

#[derive(Clone, Debug)]
struct Request {
    id: i32,
    epoch: i32,
    op: Operation,
}

#[derive(Clone, Debug)]
enum Operation {
    Load,
    Save {
        code: String,
        text: String,
        weight: String,
        old_code: String,
        old_text: String,
    },
    Delete {
        code: String,
        text: String,
    },
    Import(String),
    Export(String),
    OpenEnglishPhrases,
    Pick {
        original: String,
        for_export: bool,
    },
}

#[derive(Clone, Debug)]
enum Response {
    Loaded(List),
    Updated {
        changed: bool,
        snapshot: Result<List, String>,
    },
    Exported,
    EnglishPhrasesOpened,
    Picked(Option<PathBuf>),
    Failed(String),
}

#[derive(Deserialize)]
struct Diagnostic {
    field: Option<String>,
    line: Option<usize>,
    reason: Option<String>,
}

struct App {
    component: AceNodeDesktopWindow,
    manager: PathBuf,
    last_request: i32,
    snapshot: Option<List>,
    visible: Vec<Phrase>,
    current_page: Option<(String, usize)>,
}

impl App {
    fn boot(manager: PathBuf) -> (Self, Task<Message>) {
        let load = run_manager(
            manager.clone(),
            None,
            Request {
                id: 0,
                epoch: 0,
                op: Operation::Load,
            },
        );
        (
            Self {
                component: AceNodeDesktopWindow,
                manager,
                last_request: 0,
                snapshot: None,
                visible: Vec::new(),
                current_page: None,
            },
            load,
        )
    }

    fn update(&mut self, message: Message) -> Task<Message> {
        match message {
            Message::View(message) => self.component.on(message),
            Message::FocusNext(backward) => {
                return if backward {
                    iced::widget::operation::focus_previous()
                } else {
                    iced::widget::operation::focus_next()
                };
            }
            Message::Tick => {
                self.component.on(NodeDesktopMsg::BridgeTick);
                return self.take_request();
            }
            Message::CloseRequested => publish("AskClose", &[]),
            Message::Finished(request, response) => self.finish(request, response),
        }
        Task::none()
    }

    fn finish(&mut self, request: Request, response: Response) {
        let Some(state) = states() else { return };
        if request.id != number(&state, "request") {
            return;
        }
        let status = match response {
            Response::Loaded(list) => {
                publish("Directory", &[Str(list.directory.clone())]);
                self.snapshot = Some(list);
                self.current_page = None;
                self.update_rows(&state);
                "已读取个人短语。".into()
            }
            Response::Updated { changed, snapshot } => {
                match request.op {
                    Operation::Save {
                        code, text, weight, ..
                    } => {
                        let weight = weight
                            .parse::<u32>()
                            .map_or(weight, |weight| weight.to_string());
                        publish(
                            "Saved",
                            &[Int(request.epoch), Str(code), Str(text), Str(weight)],
                        );
                    }
                    Operation::Delete { .. } => publish("Deleted", &[Int(request.epoch)]),
                    _ => {}
                }
                match snapshot {
                    Ok(list) => {
                        self.snapshot = Some(list);
                        self.current_page = None;
                        self.update_rows(&state);
                        if changed {
                            "已写入并部署，新输入会话验证通过。已有会话请重新打开目标应用。".into()
                        } else {
                            "短语数据没有变化。".into()
                        }
                    }
                    Err(error) => {
                        self.snapshot = None;
                        if changed {
                            format!("已部署。列表刷新失败，请重新加载。{error}")
                        } else {
                            format!("数据没有变化。列表刷新失败，请重新加载。{error}")
                        }
                    }
                }
            }
            Response::Exported => "已导出短语。".into(),
            Response::EnglishPhrasesOpened => "已请求打开英文短语管理器。".into(),
            Response::Picked(path) => {
                if let Operation::Pick { original, .. } = request.op {
                    if string(&state, "path") == original {
                        let value = path
                            .and_then(|path| path.into_os_string().into_string().ok())
                            .unwrap_or_default();
                        publish("Picked", &[Str(value)]);
                        return;
                    }
                }
                "文件路径已由当前编辑保留。".into()
            }
            Response::Failed(error) => error,
        };
        publish("Completed", &[Str(status)]);
    }

    fn update_rows(&mut self, state: &[(String, AceStateValue)]) {
        let query = string(state, "query");
        let page = number(state, "page").max(0) as usize;
        if self
            .current_page
            .as_ref()
            .is_some_and(|key| key == &(query.clone(), page))
        {
            return;
        }
        let Some(list) = self.snapshot.as_ref() else {
            return;
        };
        let query_lower = query.trim().to_lowercase();
        let entries = list.entries.iter().filter(|entry| {
            entry.code.contains(&query_lower) || entry.text.to_lowercase().contains(&query_lower)
        });
        let count = entries.clone().count();
        let last = count.saturating_sub(1) / PAGE_SIZE;
        let page = page.min(last);
        self.visible = entries
            .skip(page * PAGE_SIZE)
            .take(PAGE_SIZE)
            .cloned()
            .collect();
        self.current_page = Some((query, page));
        let label = if count == 0 {
            "没有匹配的短语".into()
        } else {
            format!("{} / {} 页 · {} 条", page + 1, last + 1, count)
        };
        publish(
            "ClearRows",
            &[Str(label), Int(page as i32), Int(last as i32)],
        );
        for entry in &self.visible {
            let label = format!("{}    {}    {}", entry.code, entry.text, entry.weight);
            publish("AddRow", &[Str(label)]);
        }
    }

    fn take_request(&mut self) -> Task<Message> {
        let Some(state) = states() else {
            return Task::none();
        };
        let id = number(&state, "request");
        if id == self.last_request {
            self.update_rows(&state);
            return Task::none();
        }
        self.last_request = id;
        let field = |name| string(&state, name);
        let op = match field("op").as_str() {
            "close" => return iced::exit(),
            "choose" => {
                match number(&state, "nextRow") {
                    -2 => publish(
                        "Selected",
                        &[
                            Str(field("oldCode")),
                            Str(field("oldPhrase")),
                            Str(field("oldWeight")),
                        ],
                    ),
                    -1 => publish(
                        "Selected",
                        &[Str(String::new()), Str(String::new()), Str("1000".into())],
                    ),
                    row if row >= 0 => {
                        if let Some(phrase) = self.visible.get(row as usize) {
                            publish(
                                "Selected",
                                &[
                                    Str(phrase.code.clone()),
                                    Str(phrase.text.clone()),
                                    Str(phrase.weight.to_string()),
                                ],
                            );
                        }
                    }
                    _ => {}
                }
                return Task::none();
            }
            "load" => Operation::Load,
            "save" => Operation::Save {
                code: field("code"),
                text: field("phrase"),
                weight: field("weight"),
                old_code: field("oldCode"),
                old_text: field("oldPhrase"),
            },
            "delete" => Operation::Delete {
                code: field("oldCode"),
                text: field("oldPhrase"),
            },
            "import" => Operation::Import(field("path")),
            "export" => Operation::Export(field("path")),
            "english-phrases" => Operation::OpenEnglishPhrases,
            "pick-import" | "pick-export" => Operation::Pick {
                original: field("path"),
                for_export: field("op") == "pick-export",
            },
            _ => return Task::none(),
        };
        let revision = self
            .snapshot
            .as_ref()
            .map(|snapshot| (snapshot.revision.clone(), snapshot.directory.clone()));
        run_manager(
            self.manager.clone(),
            revision,
            Request {
                id,
                epoch: number(&state, "draftEpoch"),
                op,
            },
        )
    }

    fn view(&self) -> Element<'_, Message> {
        self.component.view_iced().map(Message::View)
    }

    fn subscription(&self) -> Subscription<Message> {
        Subscription::batch([
            iced::time::every(Duration::from_millis(20)).map(|_| Message::Tick),
            iced::window::close_requests().map(|_| Message::CloseRequested),
            iced::event::listen_with(|event, status, _| match (event, status) {
                (
                    iced::Event::Keyboard(iced::keyboard::Event::KeyPressed {
                        key: iced::keyboard::Key::Named(iced::keyboard::key::Named::Tab),
                        modifiers,
                        ..
                    }),
                    iced::event::Status::Ignored,
                ) => Some(Message::FocusNext(modifiers.shift())),
                _ => None,
            }),
        ])
    }
}

fn states() -> Option<Vec<(String, AceStateValue)>> {
    with_bridge(|bridge| bridge.states(0)).flatten()
}

fn string(state: &[(String, AceStateValue)], field: &str) -> String {
    state
        .iter()
        .find_map(|(name, value)| match value {
            Str(value) if name == field => Some(value.clone()),
            _ => None,
        })
        .unwrap_or_default()
}

fn number(state: &[(String, AceStateValue)], field: &str) -> i32 {
    state
        .iter()
        .find_map(|(name, value)| match value {
            Int(value) if name == field => Some(*value),
            _ => None,
        })
        .unwrap_or_default()
}

fn publish(message: &str, values: &[AceStateValue]) {
    if !matches!(
        with_bridge(|bridge| bridge.dispatch_typed(0, message, values)),
        Some(StepOutcome::Dispatched { .. })
    ) {
        eprintln!("autoime-phrase-manager: AV event {message} was not delivered");
    }
}

fn run_manager(
    manager: PathBuf,
    profile: Option<(String, String)>,
    request: Request,
) -> Task<Message> {
    Task::perform(
        async move {
            let operation = request.op.clone();
            let response =
                tokio::task::spawn_blocking(move || execute(&manager, profile, operation))
                    .await
                    .unwrap_or(Response::Failed("短语管理服务中断。".into()));
            (request, response)
        },
        |(request, response)| Message::Finished(request, response),
    )
}

fn execute(manager: &Path, profile: Option<(String, String)>, operation: Operation) -> Response {
    if matches!(operation, Operation::Load) {
        return match read_list(manager) {
            Ok(snapshot) => Response::Loaded(snapshot),
            Err(error) => Response::Failed(error),
        };
    }
    if let Operation::Pick { for_export, .. } = operation {
        let dialog = rfd::FileDialog::new().add_filter("TSV", &["tsv", "txt"]);
        return Response::Picked(if for_export {
            dialog.save_file()
        } else {
            dialog.pick_file()
        });
    }
    if matches!(operation, Operation::OpenEnglishPhrases) {
        let engine = std::env::var_os("AUTOIME_ENGINE_EXE")
            .map(PathBuf::from)
            .unwrap_or_else(|| manager.with_file_name("autoime_engine.exe"));
        let mut args = vec!["--open-ui", "englishphrases"];
        if let Some((_, directory)) = profile.as_ref() {
            args.extend(["--user-data-dir", directory.as_str()]);
        }
        return match invoke(&engine, &args, Duration::from_secs(55)) {
            Ok(_) => Response::EnglishPhrasesOpened,
            Err(error) => Response::Failed(error),
        };
    }
    let Some((revision, directory)) = profile else {
        return Response::Failed("请先重新加载个人短语。".into());
    };
    let mut args = vec!["phrases", "request-json"];
    let exporting = matches!(operation, Operation::Export(_));
    match &operation {
        Operation::Save {
            code,
            text,
            weight,
            old_code,
            old_text,
        } => {
            args.extend(["save", &revision, code, text, weight, old_code, old_text]);
        }
        Operation::Delete { code, text } => args.extend(["delete", &revision, code, text]),
        Operation::Import(path) => args.extend(["import", &revision, path.trim()]),
        Operation::Export(path) => {
            let path = path.trim();
            if is_phrase_source(Path::new(path), Path::new(&directory)) {
                return Response::Failed("请选择个人短语档案以外的导出位置。".into());
            }
            args.extend(["export", &revision, path]);
        }
        Operation::Load | Operation::Pick { .. } | Operation::OpenEnglishPhrases => unreachable!(),
    }
    match invoke(manager, &args, Duration::from_secs(180)) {
        Ok(_) if exporting => Response::Exported,
        Ok(data) => {
            #[derive(Deserialize)]
            struct Change {
                changed: bool,
            }
            match serde_json::from_slice::<Change>(&data) {
                Ok(change) => Response::Updated {
                    changed: change.changed,
                    snapshot: read_list(manager),
                },
                Err(_) => Response::Failed("短语操作结果无法确认，请重新加载。".into()),
            }
        }
        Err(error) => Response::Failed(error),
    }
}

fn is_phrase_source(path: &Path, directory: &Path) -> bool {
    let source = directory.join("custom_phrase.txt");
    if let (Ok(target), Ok(source)) = (path.canonicalize(), source.canonicalize()) {
        return target == source;
    }
    if !path
        .file_name()
        .is_some_and(|name| name.eq_ignore_ascii_case("custom_phrase.txt"))
    {
        return false;
    }
    let parent = path
        .parent()
        .filter(|parent| !parent.as_os_str().is_empty())
        .unwrap_or(Path::new("."));
    match (parent.canonicalize(), directory.canonicalize()) {
        (Ok(parent), Ok(directory)) => parent == directory,
        _ => path == source,
    }
}

fn read_list(manager: &Path) -> Result<List, String> {
    let stdout = invoke(manager, &["phrases", "list-json"], Duration::from_secs(15))?;
    let list: List = serde_json::from_slice(&stdout).map_err(|_| "短语管理服务返回了无效数据。")?;
    if list.version != 1 || list.revision.is_empty() {
        return Err("短语管理服务版本不兼容。".into());
    }
    Ok(list)
}

fn invoke(manager: &Path, args: &[&str], timeout: Duration) -> Result<Vec<u8>, String> {
    let argv = std::iter::once(manager.as_os_str()).chain(args.iter().map(OsStr::new));
    let mut spec = ExecutionSpec::new(argv);
    spec.deadline = Some(timeout);
    spec.tree_scope = auto_tool_execution::TreeScope::ProcessTree;
    let result = auto_tool_execution::run(&spec).map_err(|_| "无法运行短语管理服务。")?;
    let stdout = result.stdout.unwrap_or_default();
    match result.kind {
        ExitKind::Success => Ok(stdout),
        ExitKind::Failure(2) => Err(match serde_json::from_slice::<Diagnostic>(&stdout)
            .ok()
            .and_then(|diag| diag.field)
            .as_deref()
        {
            Some("code") => "短码需为 1–64 个小写英文字母。",
            Some("text") => "短语需为 1–1024 个字符，且不能包含制表符或换行。",
            Some("weight") => "权重需为 1–1000000 的整数。",
            Some("path") => "请输入或选择文件路径。",
            Some("duplicate") => "已有相同短码和文字的短语。",
            _ => "无法提交当前短语操作。",
        }
        .into()),
        ExitKind::Failure(3) => {
            let details = serde_json::from_slice::<Diagnostic>(&stdout)
                .ok()
                .and_then(|diag| Some((diag.line?, diag.reason?)));
            Err(details.map_or_else(
                || "短语数据格式有误。".into(),
                |(line, reason)| format!("第 {line} 行格式有误。{reason}"),
            ))
        }
        ExitKind::Failure(4) => Err("无法读取或写入短语档案。".into()),
        ExitKind::Failure(5) => Err("短语已被其他程序修改。请重新加载，当前草稿会保留。".into()),
        ExitKind::Failure(6) => Err("部署失败，修改已回滚。".into()),
        ExitKind::Failure(7) => Err("部署正忙，请稍后重试。".into()),
        ExitKind::Timeout { .. } => Err("短语管理服务超时，请重新加载确认结果。".into()),
        _ => Err("短语管理服务中断。".into()),
    }
}

fn run() -> Result<(), String> {
    let exe = std::env::current_exe().map_err(|error| error.to_string())?;
    let install = exe.parent().ok_or("无法定位短语管理器安装目录。")?;
    let manager = std::env::var_os("AUTOIME_CONFIG_EXE")
        .map(PathBuf::from)
        .unwrap_or_else(|| install.join("autoime-config.exe"));
    let provider = std::env::var_os("AUTOIME_PHRASE_PROVIDER_ROOT")
        .map(PathBuf::from)
        .unwrap_or_else(|| install.join("manager/ui-provider"));
    let stamp = std::fs::read_to_string(provider.join("out/f0-build-stamp.txt"))
        .map_err(|error| format!("无法读取 AV 宿主身份。{error}"))?;
    std::env::set_var("ACE_NODE_DESKTOP_ROOT", provider);
    std::env::set_var(
        "ACE_NODE_DESKTOP_PREPARED_RUSTC",
        stamp.lines().nth(2).ok_or("AV 宿主身份无效。")?,
    );

    auto_lang_core::set_ui_host_install_hook(auto_ui_runtime::install_ui_host_capabilities);
    auto_ui_runtime::install_ui_host_capabilities();
    let unit = PackageModuleInput {
        package: "app".into(),
        version: "1.0.0".into(),
        id: "main".into(),
        source: include_str!("../../src/ui/app.at").into(),
        provider: None,
    };
    let mut bridge = NodeDesktopBridge::load_package(vec![unit], "app::main", 1)?;
    bridge.open()?;
    install_bridge(bridge);
    let result = iced::application(move || App::boot(manager.clone()), App::update, App::view)
        .title("AutoInput 短语管理器")
        .subscription(App::subscription)
        .default_font(iced::Font::with_name("Microsoft YaHei UI"))
        .window(iced::window::Settings {
            size: iced::Size::new(860.0, 640.0),
            min_size: Some(iced::Size::new(700.0, 560.0)),
            exit_on_close_request: false,
            ..Default::default()
        })
        .run()
        .map_err(|error| error.to_string());
    let closed = with_bridge(NodeDesktopBridge::close_session).unwrap_or(Ok(()));
    result.and(closed)
}

fn main() {
    let prepare = std::env::args().nth(1).as_deref() == Some("--prepare-provider");
    let result = if prepare {
        ensure_ui980_provider().map(|_| ())
    } else {
        run()
    };
    if let Err(error) = result {
        eprintln!("autoime-phrase-manager: {error}");
        if !prepare {
            rfd::MessageDialog::new()
                .set_title("AutoInput 短语管理器")
                .set_description(&error)
                .set_level(rfd::MessageLevel::Error)
                .show();
        }
        std::process::exit(1);
    }
}
