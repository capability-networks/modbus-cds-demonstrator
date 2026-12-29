#!/usr/bin/env python3
"""Render the Markdown whitepapers to branded A4 PDFs using Pandoc and Chrome."""

import argparse
from pathlib import Path
import shutil
import subprocess
import sys
from tempfile import TemporaryDirectory


PAPERS = Path(__file__).resolve().parent
BROWSERS = (
    "google-chrome", "chromium", "chromium-browser",
    "/Applications/Google Chrome.app/Contents/MacOS/Google Chrome",
    "/Applications/Chromium.app/Contents/MacOS/Chromium",
)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--output-dir", type=Path, default=PAPERS.parent / "build/whitepapers",
                        help="PDF destination (default: build/whitepapers in the repository)")
    parser.add_argument("--browser", help="Chrome or Chromium executable name or path")
    args = parser.parse_args()
    if not shutil.which("pandoc"):
        parser.error("pandoc is required on PATH")
    browsers = (args.browser,) if args.browser else BROWSERS
    browser = next((shutil.which(name) for name in browsers if shutil.which(name)), None)
    if not browser:
        parser.error("install Chrome or Chromium, or specify its executable with --browser")

    sources = sorted(PAPERS.glob("*.md"))
    output = args.output_dir.resolve()
    output.mkdir(parents=True, exist_ok=True)
    with TemporaryDirectory(dir=output) as staging:
        work = Path(staging)
        for source in sources:
            html = work / source.with_suffix(".html").name
            pdf = work / source.with_suffix(".pdf").name
            subprocess.run(["pandoc", "--standalone", "--embed-resources",
                            source.name, "-o", str(html)], cwd=PAPERS, check=True)
            subprocess.run([browser, "--headless", "--disable-gpu", "--no-first-run",
                            f"--user-data-dir={work / 'profile'}", "--no-pdf-header-footer",
                            f"--print-to-pdf={pdf}", html.as_uri()], check=True)
            with pdf.open("rb") as rendered:
                if rendered.read(5) != b"%PDF-":
                    raise ValueError(f"Invalid PDF for {source.name}")
        for source in sources:
            destination = output / source.with_suffix(".pdf").name
            (work / destination.name).replace(destination)
            print(destination)


if __name__ == "__main__":
    try:
        main()
    except (OSError, ValueError, subprocess.CalledProcessError) as error:
        sys.exit(str(error))
