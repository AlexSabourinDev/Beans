from generate_shader_headers import generateShaderHeaders
from compile_shaders import compileShader
import os
import argparse

gameDir = f"{os.path.dirname(os.path.abspath(__file__))}/../VoxelGame/"

shaders = [
    ("clear_color", "clear_color_cs", "compute", "CS"),
    ("trace_voxels", "trace_voxels_cs", "compute", "CS"),
    ("debug_geometry", "debug_geometry_vs", "vertex", "VS"),
    ("debug_geometry", "debug_geometry_ps", "pixel", "PS"),
    ("copy", "copy_cs", "compute", "CS")]

if __name__ == "__main__":
    parser = argparse.ArgumentParser("Asset Compiler")
    parser.add_argument("-only_shaders", help="only recompile shaders (don't generate shader headers)", default=False)
    args = parser.parse_args()

    if not os.path.exists(f"{gameDir}/ShaderHeaders/"):
        os.mkdir(f"{gameDir}/ShaderHeaders/")

    shaderHeaderInputs = []
    shaderHeaderOutputs = []
    shaderNames = []
    for shader in shaders:
        spvOutput = f"{gameDir}/CompiledAssets/Shaders/{shader[1]}.spv"
        compileShader(f"{gameDir}/Shaders/{shader[0]}.hlsl", spvOutput, shader[2], shader[3])
        shaderHeaderInputs.append(f"{shader[1]}.spv")
        shaderHeaderOutputs.append(f"{shader[1]}.h")

        shaderNameList = shader[1].split("_")
        shaderNameList[-1] = shaderNameList[-1].upper()
        for i in range(len(shaderNameList)-1):
            shaderNameList[i] = shaderNameList[i].capitalize()
        shaderName = "".join(shaderNameList)
        shaderNames.append(shaderName)

    if(not args.only_shaders):
        generateShaderHeaders(f"{gameDir}/CompiledAssets/Shaders/", f"{gameDir}/ShaderHeaders/", shaderHeaderInputs, shaderHeaderOutputs, shaderNames)