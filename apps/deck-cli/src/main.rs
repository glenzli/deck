//! Deck command assembly. Card behavior remains owned by the pinned Shape services.
mod assistant;
mod capabilities;
mod files;
mod material_return;
mod pdf;
mod print;
mod project;
mod template_project;
mod transfer;

use serde_json::{Value, json};
use std::{env, error::Error, fmt, path::PathBuf, process::ExitCode};

type Result<T> = std::result::Result<T, Box<dyn Error>>;

#[derive(Debug)]
struct Failure {
    code: &'static str,
    message: String,
}
impl fmt::Display for Failure {
    fn fmt(&self, f: &mut fmt::Formatter<'_>) -> fmt::Result {
        f.write_str(&self.message)
    }
}
impl Error for Failure {}
fn fail(code: &'static str, message: impl Into<String>) -> Box<dyn Error> {
    Box::new(Failure {
        code,
        message: message.into(),
    })
}

fn main() -> ExitCode {
    let (report, exit) = match run() {
        Ok(result) => {
            // json! would serialize a nested Value into another owned copy.
            let mut report = json!({"schema":"deck.cli.result/1","status":"ok"});
            report["result"] = result;
            (report, ExitCode::SUCCESS)
        }
        Err(error) => {
            let code = error
                .downcast_ref::<Failure>()
                .map_or("operation_failed", |e| e.code);
            (
                json!({"schema":"deck.cli.result/1","status":"error","code":code,"message":error.to_string()}),
                ExitCode::FAILURE,
            )
        }
    };
    println!("{report}");
    exit
}

fn run() -> Result<Value> {
    let mut args = env::args_os().skip(1);
    let command = args.next().ok_or_else(usage)?;
    if command == "capabilities" {
        if args.next().is_some() {
            return Err(usage());
        }
        return Ok(capabilities::report());
    }
    if command == "assist" {
        let request = PathBuf::from(args.next().ok_or_else(usage)?);
        if args.next().is_some() {
            return Err(usage());
        }
        return assistant::run(&request);
    }
    let project = PathBuf::from(args.next().ok_or_else(usage)?);
    if command == "status" || command == "hash-file" {
        if args.next().is_some() {
            return Err(usage());
        }
        return if command == "status" {
            project::status(&project)
        } else {
            files::hash_report(&project)
        };
    }
    let request = PathBuf::from(args.next().ok_or_else(usage)?);
    let extra: Vec<_> = args.collect();
    match command.to_str() {
        Some("create") if extra.is_empty() => project::create(&project, &request),
        Some("card-kit") if extra.is_empty() => project::card_action(&project, &request),
        Some("import-raster") if extra.is_empty() => project::import_raster(&project, &request),
        Some("artwork-reference") if extra.is_empty() => {
            project::artwork_reference(&project, &request)
        }
        Some("preview-artwork") if extra.is_empty() => project::preview_artwork(&project, &request),
        Some("import-template") => {
            let name = match extra.as_slice() {
                [] => None,
                [flag, name] if flag == "--name" => Some(name.to_str().ok_or_else(usage)?),
                _ => return Err(usage()),
            };
            template_project::import(&project, &request, name)
        }
        Some("replace-template") if extra.is_empty() => {
            template_project::replace(&project, &request)
        }
        Some("export-template") if extra.is_empty() => template_project::export(&project, &request),
        Some("import-material-return") if extra.is_empty() => {
            material_return::import(&project, &request)
        }
        Some("import-transfer") => {
            let expected = match extra.as_slice() {
                [] => None,
                [flag, digest] if flag == "--expected-blake3" => {
                    Some(digest.to_str().ok_or_else(usage)?)
                }
                _ => return Err(usage()),
            };
            transfer::import(&project, &request, expected)
        }
        Some("print-pdf") => {
            let desktop = match extra.as_slice() {
                [] => None,
                [flag, path] if flag == "--desktop" => Some(PathBuf::from(path)),
                _ => return Err(usage()),
            };
            pdf::export(&project, &request, desktop.as_deref())
        }
        _ => Err(usage()),
    }
}
fn usage() -> Box<dyn Error> {
    fail(
        "usage",
        "deck-cli capabilities | status <project> | hash-file <file> | create|card-kit|import-raster|preview-artwork|import-material-return|replace-template|export-template <project> <request.json> | import-template <new-project> <cards.json|frame.svg> [--name NAME] | import-transfer <new-project> <manifest.json> [--expected-blake3 HEX] | print-pdf <project> <request.json> [--desktop <deck-desktop>]",
    )
}
