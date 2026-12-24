//! Deck's CXX session for card authoring and the local material catalog.

use shape_core::ShapeProject;
use shape_domain::{ArtifactId, RasterCrop, RevisionId};
use std::path::Path;

#[cxx::bridge(namespace = "deck::desktop")]
mod ffi {
    struct ProjectSnapshotWire {
        project_id: String,
        project_name: String,
        bundle_path: String,
        artifacts: Vec<ArtifactSummaryWire>,
    }

    struct ArtifactSummaryWire {
        id: String,
        name: String,
        kind_key: String,
        accepted_revision_id: String,
    }

    extern "Rust" {
        type DesktopSession;

        fn create_desktop_project(path: &str, name: &str) -> Result<Box<DesktopSession>>;
        fn open_desktop_session(path: &str) -> Result<Box<DesktopSession>>;
        fn session_snapshot(self: &DesktopSession) -> Result<ProjectSnapshotWire>;
        fn session_card_kit_action_json(self: &mut DesktopSession, request: &str)
        -> Result<String>;
        fn session_import_raster(
            self: &mut DesktopSession,
            path: &str,
            name: &str,
        ) -> Result<ProjectSnapshotWire>;
        fn session_crop_raster(
            self: &mut DesktopSession,
            artifact: &str,
            expected_revision: &str,
            x: u32,
            y: u32,
            width: u32,
            height: u32,
        ) -> Result<()>;
    }
}

#[derive(Debug)]
struct DesktopSession {
    project: ShapeProject,
    bundle_path: String,
}

fn check_deck_path(path: &Path) -> Result<(), String> {
    if path
        .extension()
        .and_then(|extension| extension.to_str())
        .is_some_and(|extension| extension.eq_ignore_ascii_case("deck"))
    {
        return Ok(());
    }
    Err("Choose a local .deck project folder.".into())
}

fn create_desktop_project(path: &str, name: &str) -> Result<Box<DesktopSession>, String> {
    check_deck_path(Path::new(path))?;
    let project = ShapeProject::create(path, name).map_err(|error| error.to_string())?;
    desktop_session(project, path)
}

fn open_desktop_session(path: &str) -> Result<Box<DesktopSession>, String> {
    check_deck_path(Path::new(path))?;
    let canonical = std::fs::canonicalize(path).map_err(|error| error.to_string())?;
    check_deck_path(&canonical)?;
    let project = ShapeProject::open(canonical).map_err(|error| error.to_string())?;
    desktop_session(project, path)
}

fn desktop_session(project: ShapeProject, path: &str) -> Result<Box<DesktopSession>, String> {
    let canonical = std::fs::canonicalize(path).map_err(|error| error.to_string())?;
    Ok(Box::new(DesktopSession {
        project,
        bundle_path: canonical.to_string_lossy().into_owned(),
    }))
}

impl DesktopSession {
    fn session_snapshot(&self) -> Result<ffi::ProjectSnapshotWire, String> {
        let snapshot = self.project.snapshot().map_err(|error| error.to_string())?;
        let artifacts = snapshot
            .artifacts
            .into_iter()
            .map(|artifact| {
                let value =
                    serde_json::to_value(artifact.kind).map_err(|error| error.to_string())?;
                let kind = value.as_str().ok_or("invalid artifact kind")?;
                Ok(ffi::ArtifactSummaryWire {
                    id: artifact.id.to_string(),
                    name: artifact.name,
                    kind_key: kind.to_owned(),
                    accepted_revision_id: artifact
                        .accepted_revision
                        .map_or_else(String::new, |revision| revision.to_string()),
                })
            })
            .collect::<Result<Vec<_>, String>>()?;
        Ok(ffi::ProjectSnapshotWire {
            project_id: snapshot.metadata.id.to_string(),
            project_name: snapshot.metadata.name,
            bundle_path: self.bundle_path.clone(),
            artifacts,
        })
    }

    fn session_card_kit_action_json(&mut self, request: &str) -> Result<String, String> {
        self.project
            .card_kit_action_json(request)
            .map_err(|error| error.to_string())
    }

    fn session_import_raster(
        &mut self,
        path: &str,
        name: &str,
    ) -> Result<ffi::ProjectSnapshotWire, String> {
        self.project
            .import_raster(path, name)
            .map_err(|error| error.to_string())?;
        self.session_snapshot()
    }

    fn session_crop_raster(
        &mut self,
        artifact: &str,
        expected_revision: &str,
        x: u32,
        y: u32,
        width: u32,
        height: u32,
    ) -> Result<(), String> {
        let artifact = artifact
            .parse::<ArtifactId>()
            .map_err(|error| error.to_string())?;
        let expected = expected_revision
            .parse::<RevisionId>()
            .map_err(|error| error.to_string())?;
        let candidate = self
            .project
            .propose_raster_crop(
                artifact,
                expected,
                RasterCrop {
                    x,
                    y,
                    width,
                    height,
                },
            )
            .map_err(|error| error.to_string())?;
        self.project
            .accept_raster_crop(candidate)
            .map_err(|error| error.to_string())?;
        Ok(())
    }
}
