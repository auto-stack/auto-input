use ace_av::console_host::ConsoleCapture;
use ace_av::foreign_source::{compile_foreign_program, execute_foreign_program};
use ace_av_core::av::CancelFlag;
use ace_av_core::contract::{ExecOutcome, Value};
use ace_av_core::foreign_exec::{
    ForeignCallable, ForeignStub, ForeignStubTable, OutBufferFrame, OutBufferRights,
    ViewOutBytesI32Fn,
};
use ace_core::runtime_contract::sha256_hex;
use ace_foreign_contract::manual::{HostAuthority, ManualManifest, SOURCE_CAP};
use ace_foreign_contract::resource::{ResKind, ResOut, ResourceForm};
use base64::prelude::*;
use libloading::os::windows::Library;
use serde_json::{json, Value as Json};
use std::error::Error;
use std::fs;
use std::path::Path;

type Result<T> = std::result::Result<T, Box<dyn Error>>;
type ScalarCall = unsafe extern "C" fn(*const u8, u64) -> i32;

struct Shutdown(Option<ScalarCall>);

impl Shutdown {
    fn is_open(&self) -> bool {
        self.0
            .is_some_and(|op| unsafe { op(b"closed".as_ptr(), 6) == 0 })
    }
}

impl Drop for Shutdown {
    fn drop(&mut self) {
        if let Some(op) = self.0.filter(|_| self.is_open()) {
            unsafe { op(b"close".as_ptr(), 5) };
        }
    }
}

fn field<'a>(descriptor: &'a Json, name: &str) -> Result<&'a str> {
    descriptor[name]
        .as_str()
        .ok_or_else(|| format!("invalid provider descriptor field: {name}").into())
}

fn run(closure: &Path, provider: &str, source_path: &Path, interrupt: bool) -> Result<Json> {
    if provider.is_empty()
        || !provider
            .bytes()
            .all(|ch| ch.is_ascii_lowercase() || ch.is_ascii_digit() || ch == b'_')
    {
        return Err("invalid provider name".into());
    }
    let descriptor: Json = serde_json::from_slice(&fs::read(
        closure.join(format!("{provider}.descriptor.json")),
    )?)?;
    let dll_name = format!("{provider}.dll");
    if field(&descriptor, "schema")? != "plan1093.provider-descriptor/1"
        || field(&descriptor, "kind")? != "c"
        || field(&descriptor, "provider")? != provider
        || field(&descriptor, "dll")? != dll_name
    {
        return Err("foreign.identity: descriptor does not identify this C provider".into());
    }
    let dll = closure.join(&dll_name).canonicalize()?;
    let digest = sha256_hex(&fs::read(&dll)?);
    if digest != field(&descriptor, "artifact_sha256")? {
        return Err("foreign.artifact: provider DLL SHA-256 mismatch".into());
    }
    let header = BASE64_STANDARD.decode(field(&descriptor, "source_b64")?)?;
    let provider_digest = ace_foreign_contract::blake3_hex(&header);
    if provider_digest != field(&descriptor, "provider_digest")? {
        return Err("foreign.identity: C header digest mismatch".into());
    }
    let manifest: ManualManifest =
        serde_json::from_slice(&BASE64_STANDARD.decode(field(&descriptor, "manifest_b64")?)?)?;
    if manifest.provider != provider || manifest.target != "x86_64-pc-windows-msvc" {
        return Err(
            "foreign.identity: manifest does not identify this Windows x64 provider".into(),
        );
    }
    let authority = HostAuthority {
        review_id: manifest.review_id.clone(),
        contract_digest: manifest.contract_digest()?,
        provider: provider.into(),
        provider_digest,
        header_digest: manifest.header_digest.clone(),
        physical_table_digest: manifest.physical_table_digest.clone(),
        target: manifest.target.clone(),
        capabilities: manifest.facts.capabilities.iter().cloned().collect(),
        available_symbols: manifest
            .facts
            .functions
            .iter()
            .map(|f| f.symbol.clone())
            .collect(),
        binding_generation: 1,
    };
    let admitted = manifest.clone().admit(&authority)?;
    let caps = [
        SOURCE_CAP,
        "foreign.scalar",
        "foreign.resource",
        "console.stdout",
    ]
    .map(str::to_owned);
    let source = fs::read_to_string(source_path)?;
    let program = compile_foreign_program(&source, "replay.at", "d_main", &caps, &admitted)
        .map_err(|diag| format!("{diag}"))?;

    // Search only the provider directory and System32 for native dependencies.
    let library = unsafe { Library::load_with_flags(&dll, 0x100 | 0x800)? };
    let mut shutdown = Shutdown(None);
    let mut table = ForeignStubTable::new(1);
    for function in &manifest.facts.functions {
        let signature = function
            .resource
            .as_ref()
            .ok_or("foreign.unsupported-shape")?;
        let symbol = function.symbol.as_bytes();
        let callable = match (&signature.params[..], &signature.form) {
            ([ResKind::ViewText], ResourceForm::Pure { ret: ResOut::I32 }) => {
                let operation = unsafe { *library.get::<ScalarCall>(symbol)? };
                if provider == "autoime_rime_replay" && symbol == b"rime_op" {
                    shutdown.0 = Some(operation);
                }
                ForeignCallable::PureI32(operation)
            }
            ([ResKind::ViewText, ResKind::OutBytes], ResourceForm::Pure { ret: ResOut::I32 }) => {
                ForeignCallable::ViewOutBytesToI32(unsafe {
                    *library.get::<ViewOutBytesI32Fn>(symbol)?
                })
            }
            _ => return Err(format!("foreign.unsupported-shape: {}", function.symbol).into()),
        };
        table.insert(ForeignStub::new(
            provider.into(),
            function.symbol.clone(),
            manifest.facts.content_version.clone(),
            1,
            callable,
        ))?;
    }
    for (id, capacity) in [(1, 2), (2, 8192), (3, 8192), (4, 8192)] {
        table.register_out_buffer(
            id,
            OutBufferFrame::new(
                "av",
                "guest",
                1,
                vec![0; capacity],
                0,
                capacity,
                OutBufferRights::ReadWrite,
            ),
        );
    }
    let mut console = ConsoleCapture::default();
    let (outcome, _) = execute_foreign_program(
        &program,
        &caps,
        &CancelFlag::new(false),
        &mut console,
        &mut table,
    )
    .map_err(|diag| format!("{diag}"))?;
    let value = match outcome {
        ExecOutcome::Success {
            value: Value::I32(value),
            ..
        } => value,
        other => return Err(format!("AV replay failed: {other:?}").into()),
    };
    if interrupt && value == 73 && shutdown.is_open() {
        // The recovery case deliberately exits with a live Rime instance. This
        // skips Rust destructors and the normal Rime finalization path.
        std::process::exit(73);
    }
    if shutdown.is_open() {
        return Err("Auto replay returned without closing its Rime instance".into());
    }
    let mut frames = Vec::new();
    for id in 1..=4 {
        let frame = table.out_buffer(id).ok_or("missing replay frame")?;
        frames.push(std::str::from_utf8(&frame.backing[..frame.last_published])?.to_owned());
        table
            .close_out_buffer(id)
            .map_err(|error| format!("{error:?}"))?;
    }
    Ok(
        json!({"value":value,"frames":frames,"dispatches":table.callee_count(),"provider_sha256":digest}),
    )
}

fn main() -> Result<()> {
    let args: Vec<_> = std::env::args_os().collect();
    let interrupt = args.len() == 5 && args[4] == "--interrupt";
    if args.len() != 4 && !interrupt {
        return Err(
            "usage: autoime-av-replay <closure-dir> <provider> <source.at> [--interrupt]".into(),
        );
    }
    let worker = std::thread::Builder::new()
        .name("autoime-av-replay".into())
        .stack_size(16 * 1024 * 1024)
        .spawn(move || {
            let provider = args[2].to_str().ok_or("provider is not valid UTF-8")?;
            run(
                Path::new(&args[1]),
                provider,
                Path::new(&args[3]),
                interrupt,
            )
            .map_err(|error| error.to_string())
        })?;
    println!(
        "{}",
        worker.join().map_err(|_| "AV replay worker panicked")??
    );
    Ok(())
}
