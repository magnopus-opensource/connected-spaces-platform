import { join } from "node:path";

type BuildType = "debug" | "release";

const ROOT = Deno.cwd();
const BUILD_TYPES: Record<BuildType, { config: string; preset: string }> = {
  debug: { config: "Debug", preset: "debug-static" },
  release: { config: "Release", preset: "release-static" },
};

const TYPESCRIPT_SOURCE = join(ROOT, "Tools", "WrapperGenerator", "Output", "TypeScript");
const BINARY_DESTINATIONS = [
  join(ROOT, "..", "codecomponent", "node_modules", "connected-spaces-platform.web"),
  join(ROOT, "..", "codecomponent", "npm_override", "connected-spaces-platform-web-api", "node_modules", "connected-spaces-platform.web"),
  join(ROOT, "..", "connected-spaces-platform-web-api", "node_modules", "connected-spaces-platform.web"),
  join(ROOT, "..", "connected-spaces-platform-web-api", "npm_override", "connected-spaces-platform"),
];
const TYPESCRIPT_DESTINATIONS = [
  join(ROOT, "..", "codecomponent", "node_modules", "connected-spaces-platform.web"),
  join(ROOT, "..", "codecomponent", "npm_override", "connected-spaces-platform-web-api", "node_modules", "connected-spaces-platform.web"),
  join(ROOT, "..", "connected-spaces-platform-web-api", "node_modules", "connected-spaces-platform.web"),
  join(ROOT, "..", "connected-spaces-platform-web-api", "npm_override", "connected-spaces-platform"),
];

function logCommand(command: string, args: string[]): void {
  console.log(`\n$ ${[command, ...args].join(" ")}`);
}

async function runCommand(
  command: string,
  args: string[],
  options: { cwd?: string; env?: Record<string, string> } = {},
): Promise<void> {
  logCommand(command, args);
  const child = new Deno.Command(command, {
    args,
    cwd: options.cwd ?? ROOT,
    env: options.env,
    stdout: "inherit",
    stderr: "inherit",
  }).spawn();
  const result = await child.status;

  if (!result.success) {
    throw new Error(`Command failed with exit code ${result.code}: ${command}`);
  }
}

async function tryLstat(path: string): Promise<Deno.FileInfo | undefined> {
  try {
    return await Deno.lstat(path);
  } catch (error) {
    if (error instanceof Deno.errors.NotFound) {
      return undefined;
    }
    throw error;
  }
}

async function resolveOnPath(command: string): Promise<string> {
  const result = await new Deno.Command("which", {
    args: [command],
    stdout: "piped",
    stderr: "null",
  }).output();
  if (!result.success) {
    throw new Error(`Could not find '${command}' on PATH.`);
  }
  return new TextDecoder().decode(result.stdout).trim();
}

async function resolveEmscriptenCompiler(name: "emcc" | "em++"): Promise<string> {
  const emsdk = Deno.env.get("EMSDK");
  if (emsdk) {
    const candidate = join(emsdk, "upstream", "emscripten", name);
    if ((await tryLstat(candidate))?.isFile) {
      return candidate;
    }
  }
  return await resolveOnPath(name);
}

function getPython(): string {
  const configuredPython = Deno.env.get("PYTHON");
  if (configuredPython) {
    return configuredPython;
  }

  const virtualEnv = Deno.env.get("VIRTUAL_ENV");
  return virtualEnv ? join(virtualEnv, "bin", "python") : "python3";
}

async function runWrapperGenerator(): Promise<void> {
  const python = getPython();
  await runCommand(python, ["-c", "import chevron, jinja2"]);
  await runCommand(python, [
    join("Tools", "WrapperGenerator", "WrapperGenerator.py"),
    "--generate_typescript",
  ]);
}

async function copyDirectoryContents(source: string, destination: string): Promise<void> {
  const sourceInfo = await Deno.stat(source);
  if (!sourceInfo.isDirectory) {
    throw new Error(`Copy source is not a directory: ${source}`);
  }

  let destinationPath = destination;
  const destinationInfo = await tryLstat(destinationPath);
  if (destinationInfo?.isSymlink) {
    destinationPath = await Deno.realPath(destinationPath);
    if (!(await Deno.stat(destinationPath)).isDirectory) {
      throw new Error(`Destination symlink does not point to a directory: ${destination}`);
    }
  } else if (destinationInfo && !destinationInfo.isDirectory) {
    throw new Error(`Destination exists and is not a directory: ${destination}`);
  }

  await Deno.mkdir(destinationPath, { recursive: true });

  for await (const entry of Deno.readDir(source)) {
    const sourcePath = join(source, entry.name);
    const destinationEntryPath = join(destinationPath, entry.name);
    const sourceEntryInfo = await Deno.lstat(sourcePath);
    const existingEntryInfo = await tryLstat(destinationEntryPath);

    if (sourceEntryInfo.isSymlink) {
      if (existingEntryInfo?.isDirectory) {
        throw new Error(`Cannot replace destination directory with symlink: ${destinationEntryPath}`);
      }
      if (existingEntryInfo) {
        await Deno.remove(destinationEntryPath);
      }
      await Deno.symlink(await Deno.readLink(sourcePath), destinationEntryPath);
    } else if (sourceEntryInfo.isDirectory) {
      if (existingEntryInfo && !existingEntryInfo.isDirectory && !existingEntryInfo.isSymlink) {
        throw new Error(`Cannot replace destination file with directory: ${destinationEntryPath}`);
      }
      await copyDirectoryContents(sourcePath, destinationEntryPath);
    } else if (sourceEntryInfo.isFile) {
      if (existingEntryInfo?.isDirectory) {
        throw new Error(`Cannot replace destination directory with file: ${destinationEntryPath}`);
      }
      await Deno.copyFile(sourcePath, destinationEntryPath);
    }
  }
}

async function copyBinaryArtifacts(type: BuildType): Promise<void> {
  const { config } = BUILD_TYPES[type];
  const binarySource = join(ROOT, "build", `emscripten-${type}`, "build", config, "LegacyEmscriptenWrapper");
  const requiredFiles = [
    "ConnectedSpacesPlatform_WASM.js",
    "ConnectedSpacesPlatform_WASM.wasm",
  ];
  for (const file of requiredFiles) {
    if (!(await tryLstat(join(binarySource, file)))?.isFile) {
      throw new Error(`Missing Wasm build artifact: ${join(binarySource, file)}`);
    }
  }

  const optionalFiles = [
    "ConnectedSpacesPlatform_WASM.worker.js",
    ...(type === "debug" ? ["ConnectedSpacesPlatform_WASM.wasm.debug.wasm"] : []),
  ];
  const files = [...requiredFiles];
  for (const file of optionalFiles) {
    if ((await tryLstat(join(binarySource, file)))?.isFile) {
      files.push(file);
    }
  }

  for (const destination of BINARY_DESTINATIONS) {
    const buildDestination = join(destination, config);
    await Deno.mkdir(buildDestination, { recursive: true });
    for (const file of files) {
      await Deno.copyFile(join(binarySource, file), join(buildDestination, file));
    }
    console.log(`Copied ${config} Wasm artifacts to ${buildDestination}`);
  }
}

async function copyTypeScriptArtifacts(): Promise<void> {
  if (!(await tryLstat(TYPESCRIPT_SOURCE))?.isDirectory) {
    throw new Error(`TypeScript output not found: ${TYPESCRIPT_SOURCE}`);
  }

  for (const destination of TYPESCRIPT_DESTINATIONS) {
    await copyDirectoryContents(TYPESCRIPT_SOURCE, destination);
    console.log(`Copied TypeScript wrappers to ${destination}`);
  }
}

async function installAndConfigure(type: BuildType): Promise<void> {
  const { config, preset } = BUILD_TYPES[type];
  const outputFolder = join("build", `emscripten-${type}`);
  const emcc = await resolveEmscriptenCompiler("emcc");
  const emxx = await resolveEmscriptenCompiler("em++");
  const compilerExecutables = JSON.stringify({ c: emcc, cpp: emxx });
  const policyEnv = { CMAKE_POLICY_VERSION_MINIMUM: "3.5" };

  await runCommand(Deno.env.get("CONAN") ?? "conan", [
    "install",
    ".",
    "-of",
    outputFolder,
    "-s",
    `build_type=${config}`,
    "--build=missing",
    "--profile:host=profiles/host/emscripten",
    "-c",
    `tools.build:compiler_executables=${compilerExecutables}`,
  ], { env: policyEnv });

  await runCommand("cmake", [
    "--preset",
    preset,
    "-DCSP_BUILD_LEGACY_EMSCRIPTEN=1",
    "-DWASM_WITH_NODE=1",
    "-DUSE_LEGACY_WRAPPER_GEN=1",
  ], { env: policyEnv });
}

async function build(type: BuildType, configure: boolean): Promise<void> {
  await runWrapperGenerator();
  if (configure) {
    await installAndConfigure(type);
  }

  await runCommand("cmake", ["--build", "--preset", BUILD_TYPES[type].preset], {
    env: { CMAKE_POLICY_VERSION_MINIMUM: "3.5" },
  });
  await copyBinaryArtifacts(type);
  await copyTypeScriptArtifacts();
  console.log(`\n${BUILD_TYPES[type].config} Wasm build completed successfully.`);
}

async function copyOnly(type: BuildType): Promise<void> {
  await copyBinaryArtifacts(type);
  await copyTypeScriptArtifacts();
}

function printUsage(): void {
  console.log(`Usage: deno run --allow-all mac-build.ts <command> [--type debug|release]

Commands:
  init        Install dependencies, configure, build, and copy artifacts
  update      Build using the existing Conan/CMake configuration and copy artifacts
  typescript  Generate and copy TypeScript wrappers only
  copy        Copy existing Wasm and TypeScript artifacts only

Set PYTHON to the Python executable containing chevron and jinja2, and CONAN to
the Conan executable if they are not on PATH. Activating the environment containing
both tools is recommended.`);
}

function parseBuildType(args: string[]): BuildType {
  let value = "debug";
  for (let index = 0; index < args.length; index++) {
    const arg = args[index];
    if (arg === "--type" || arg === "-t") {
      value = args[++index] ?? "";
    } else if (arg.startsWith("--type=")) {
      value = arg.slice("--type=".length);
    } else {
      throw new Error(`Unknown option: ${arg}`);
    }
  }

  const normalized = value.toLowerCase();
  if (normalized !== "debug" && normalized !== "release") {
    throw new Error("Build type must be either 'debug' or 'release'.");
  }
  return normalized;
}

async function main(): Promise<void> {
  if (!(await tryLstat(join(ROOT, "CMakeLists.txt")))?.isFile) {
    throw new Error("Run this script from the connected-spaces-platform repository root.");
  }

  const [command, ...args] = Deno.args;
  if (!command || command === "--help" || command === "-h") {
    printUsage();
    return;
  }

  if (command === "typescript") {
    if (args.length > 0) {
      throw new Error("The typescript command does not accept options.");
    }
    await runWrapperGenerator();
    await copyTypeScriptArtifacts();
    return;
  }

  const type = parseBuildType(args);
  switch (command) {
    case "init":
      await build(type, true);
      break;
    case "update":
      await build(type, false);
      break;
    case "copy":
      await copyOnly(type);
      break;
    default:
      throw new Error(`Unknown command: ${command}`);
  }
}

try {
  await main();
} catch (error) {
  console.error(`\nBuild failed: ${error instanceof Error ? error.message : String(error)}`);
  Deno.exit(1);
}
