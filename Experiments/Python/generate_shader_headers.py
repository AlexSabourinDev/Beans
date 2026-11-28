import os
import subprocess

scriptDir = os.path.dirname(os.path.abspath(__file__))

def generateShaderHeaders(inputFilePath, outputFilePath, inputFiles, outputFiles, shaderNames):
    shaderNames = ",".join(shaderNames)
    inputFileString = ",".join(inputFiles)
    outputFileString = ",".join(outputFiles)
    codegenArgs = [f"{scriptDir}/../x64/Debug/ShaderHeaderGenerator.exe",
                               f"-ip = \'{inputFilePath}\'",
                               f"-op = \'{outputFilePath}\'",
                               f"-if = \'{inputFileString}\'",
                               f"-of = \'{outputFileString}\'",
                               f"-n = \'{shaderNames}\'"]

    codegenArgs[1] = codegenArgs[1].replace("\\", "/")
    codegenArgs[2] = codegenArgs[2].replace("\\", "/")

    commandLine = " ".join(codegenArgs)
    
    print(f"Generating {outputFileString}")
    print(f"Running {commandLine}")
    subprocess.run(commandLine, capture_output=True)


if __name__ == "__main__":
    if not os.path.exists(f"{scriptDir}/../ShaderHeaders/"):
        os.mkdir(f"{scriptDir}/../ShaderHeaders/")

    for e in os.scandir(f"{scriptDir}/../Assets/Shaders"):
        if e.is_file():
            basename = os.path.basename(e.path)
            filename, ext = os.path.splitext(basename)
            if ext == ".hlsl":
                  generateShaderHeader(f"{scriptDir}/../CompiledAssets/Shaders/{filename}.spv", f"{scriptDir}/../ShaderHeaders/{filename}.h")

