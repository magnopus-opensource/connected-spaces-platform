# External Tools

## Clang Format
The formatter used in the project is Clang Format, the configuration file is contained at the root of the repository, ".clang-format".
Clang is clever in the way that it searches for the format file upto the root of the project and applies it throughout, meaning it is simple to configure once and just run the tool.

There is a Visual Studio Extension [available ](https://marketplace.visualstudio.com/items?itemName=LLVMExtensions.ClangFormat&ssr=false#overview).

CI checks formatting with Clang Format 22.1.5 (see `.github/workflows/ensure-source-formatted.yml`), so use that version locally, as other versions can format differently. Vendored third-party code is listed in `.clang-format-ignore` at the root of the repository and is skipped.

To create a runnable external tool, simply go to **Tools -> External Tools... -> Add**
>  - Title: Clang-Format File
>  - Command: C:\Program Files\LLVM\bin\clang-format.exe
>  - Arguments: -i "$(ItemPath)"
>  - Use Output Window: Ticked
