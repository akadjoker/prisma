// Ported from SDKmesh.cpp and SDKmesh.h (MIT, Microsoft): CDXUTSDKMesh as the tutorials use it.
// Only what a mesh with one frame of static triangles needs: vertex and index buffers, meshes, subsets and the diffuse
// texture of each material. Frames, animation, normal and specular textures are not read.

class SdkSubset
{
    public int MaterialID = 0;
    public int PrimitiveType = 0;
    public int IndexStart = 0;
    public int IndexCount = 0;
    public int VertexStart = 0;
    public int VertexCount = 0;
}

class SdkMaterial
{
    public string DiffuseTexture = "";
    public int DiffuseRV = 0;
}

class SdkVertexBuffer
{
    public int NumVertices = 0;
    public int SizeBytes = 0;
    public int StrideBytes = 0;
    public int Buffer = 0;
}

class SdkIndexBuffer
{
    public int NumIndices = 0;
    public int SizeBytes = 0;
    public int IndexType = 0;
    public int Buffer = 0;
}

class SdkMeshEntry
{
    public int[] VertexBuffers = null;
    public int IndexBuffer = 0;
    public int[] Subsets = null;
}

class SdkMesh
{
    public const int SDKMESH_FILE_VERSION = 101;
    public const int MAX_MESH_NAME = 100;
    public const int MAX_SUBSET_NAME = 100;
    public const int MAX_MATERIAL_NAME = 100;
    public const int MAX_TEXTURE_NAME = 260;
    public const int MAX_MATERIAL_PATH = 260;
    public const int PT_TRIANGLE_LIST = 0;
    public const int PT_TRIANGLE_STRIP = 1;
    public const int PT_LINE_LIST = 2;
    public const int PT_LINE_STRIP = 3;
    public const int PT_POINT_LIST = 4;
    public const int PT_TRIANGLE_LIST_ADJ = 5;
    public const int PT_TRIANGLE_STRIP_ADJ = 6;
    public const int PT_LINE_LIST_ADJ = 7;
    public const int PT_LINE_STRIP_ADJ = 8;
    public const int IT_16BIT = 0;
    public const int IT_32BIT = 1;
    public const int ERROR_RESOURCE_VALUE = -1;

    SdkVertexBuffer[] vertexBufferArray = null;
    SdkIndexBuffer[] indexBufferArray = null;
    SdkMeshEntry[] meshArray = null;
    SdkSubset[] subsetArray = null;
    SdkMaterial[] materialArray = null;
    int whiteRV = 0;

    static int Read16(byte[] data, int at)
    {
        return data[at] | (data[at + 1] << 8);
    }

    static int Read32(byte[] data, int at)
    {
        return data[at] | (data[at + 1] << 8) | (data[at + 2] << 16) | (data[at + 3] << 24);
    }

    static string ReadString(byte[] data, int at, int maxLength)
    {
        string s = "";
        for (int i = 0; i < maxLength && data[at + i] != 0; i++)
        {
            s += (char)data[at + i];
        }
        return s;
    }

    static byte[] Slice(byte[] data, int at, int size)
    {
        byte[] part = new byte[size];
        Array.Copy(data, at, part, 0, size);
        return part;
    }

    public bool Create(string path)
    {
        byte[] data = File.ReadAllBytes(path);
        if (data == null || data.Length < 104)
        {
            Console.WriteLine("SdkMesh: cannot read " + path);
            return false;
        }

        string meshPath = "";
        int lastSlash = path.LastIndexOf('/');
        if (lastSlash >= 0)
        {
            meshPath = path.Substring(0, lastSlash + 1);
        }

        int version = Read32(data, 0);
        int numVertexBuffers = Read32(data, 32);
        int numIndexBuffers = Read32(data, 36);
        int numMeshes = Read32(data, 40);
        int numTotalSubsets = Read32(data, 44);
        int numMaterials = Read32(data, 52);
        int vertexStreamHeadersOffset = Read32(data, 56);
        int indexStreamHeadersOffset = Read32(data, 64);
        int meshDataOffset = Read32(data, 72);
        int subsetDataOffset = Read32(data, 80);
        int materialDataOffset = Read32(data, 96);
        if (version != SDKMESH_FILE_VERSION)
        {
            Console.WriteLine("SdkMesh: " + path + " is not an SDKMESH version 101 file");
            return false;
        }

        vertexBufferArray = new SdkVertexBuffer[numVertexBuffers];
        for (int i = 0; i < numVertexBuffers; i++)
        {
            int at = vertexStreamHeadersOffset + i * 288;
            SdkVertexBuffer vb = new SdkVertexBuffer();
            vb.NumVertices = Read32(data, at);
            vb.SizeBytes = Read32(data, at + 8);
            vb.StrideBytes = Read32(data, at + 16);
            int dataOffset = Read32(data, at + 280);

            vb.Buffer = ZP.zp_buffer_create(ZP.ZP_BUFFER_VERTEX, ZP.ZP_UPDATE_STATIC, ZP.ZP_INDEX_U16, vb.SizeBytes);
            if (vb.Buffer == 0)
            {
                return false;
            }
            ZP.zp_buffer_update_u8(vb.Buffer, 0, Slice(data, dataOffset, vb.SizeBytes), vb.SizeBytes);
            vertexBufferArray[i] = vb;
        }

        indexBufferArray = new SdkIndexBuffer[numIndexBuffers];
        for (int i = 0; i < numIndexBuffers; i++)
        {
            int at = indexStreamHeadersOffset + i * 32;
            SdkIndexBuffer ib = new SdkIndexBuffer();
            ib.NumIndices = Read32(data, at);
            ib.SizeBytes = Read32(data, at + 8);
            ib.IndexType = Read32(data, at + 16);
            int dataOffset = Read32(data, at + 24);

            ib.Buffer = ZP.zp_buffer_create(ZP.ZP_BUFFER_INDEX, ZP.ZP_UPDATE_STATIC, ib.IndexType == IT_32BIT ? ZP.ZP_INDEX_U32 : ZP.ZP_INDEX_U16, ib.SizeBytes);
            if (ib.Buffer == 0)
            {
                return false;
            }
            ZP.zp_buffer_update_u8(ib.Buffer, 0, Slice(data, dataOffset, ib.SizeBytes), ib.SizeBytes);
            indexBufferArray[i] = ib;
        }

        meshArray = new SdkMeshEntry[numMeshes];
        for (int i = 0; i < numMeshes; i++)
        {
            int at = meshDataOffset + i * 224;
            SdkMeshEntry mesh = new SdkMeshEntry();
            int vertexBufferCount = data[at + MAX_MESH_NAME];
            mesh.VertexBuffers = new int[vertexBufferCount];
            for (int v = 0; v < vertexBufferCount; v++)
            {
                mesh.VertexBuffers[v] = Read32(data, at + 104 + v * 4);
            }
            mesh.IndexBuffer = Read32(data, at + 168);
            int numSubsets = Read32(data, at + 172);
            int subsetOffset = Read32(data, at + 208);
            mesh.Subsets = new int[numSubsets];
            for (int s = 0; s < numSubsets; s++)
            {
                mesh.Subsets[s] = Read32(data, subsetOffset + s * 4);
            }
            meshArray[i] = mesh;
        }

        subsetArray = new SdkSubset[numTotalSubsets];
        for (int i = 0; i < numTotalSubsets; i++)
        {
            int at = subsetDataOffset + i * 144;
            SdkSubset subset = new SdkSubset();
            subset.MaterialID = Read32(data, at + MAX_SUBSET_NAME);
            subset.PrimitiveType = Read32(data, at + 104);
            subset.IndexStart = Read32(data, at + 112);
            subset.IndexCount = Read32(data, at + 120);
            subset.VertexStart = Read32(data, at + 128);
            subset.VertexCount = Read32(data, at + 136);
            subsetArray[i] = subset;
        }

        materialArray = new SdkMaterial[numMaterials];
        for (int i = 0; i < numMaterials; i++)
        {
            int at = materialDataOffset + i * 1256;
            SdkMaterial material = new SdkMaterial();
            material.DiffuseTexture = ReadString(data, at + MAX_MATERIAL_NAME + MAX_MATERIAL_PATH, MAX_TEXTURE_NAME);
            if (material.DiffuseTexture.Length > 0)
            {
                material.DiffuseRV = Dds.Load(meshPath + material.DiffuseTexture, true);
                if (material.DiffuseRV == 0)
                {
                    Console.WriteLine("SdkMesh: cannot load " + meshPath + material.DiffuseTexture + ", drawing with a white texture");
                    material.DiffuseRV = ERROR_RESOURCE_VALUE;
                    if (whiteRV == 0)
                    {
                        whiteRV = ZP.zp_texture_create(ZP.ZP_TEXTURE_2D, ZP.ZP_FORMAT_RGBA8_SRGB, 1, 1, 1, 1, 1, ZP.ZP_TEXTURE_SAMPLED);
                        ZP.zp_texture_update(whiteRV, 0, 0, new byte[] { 255, 255, 255, 255 }, 4);
                    }
                }
            }
            materialArray[i] = material;
        }
        return true;
    }

    public void Destroy()
    {
        if (whiteRV != 0)
        {
            ZP.zp_texture_destroy(whiteRV);
            whiteRV = 0;
        }
        for (int i = 0; i < materialArray.Length; i++)
        {
            if (materialArray[i].DiffuseRV > 0)
            {
                ZP.zp_texture_destroy(materialArray[i].DiffuseRV);
            }
        }
        for (int i = 0; i < indexBufferArray.Length; i++)
        {
            ZP.zp_buffer_destroy(indexBufferArray[i].Buffer);
        }
        for (int i = 0; i < vertexBufferArray.Length; i++)
        {
            ZP.zp_buffer_destroy(vertexBufferArray[i].Buffer);
        }
    }

    public int GetPrimitiveType(int primType)
    {
        int retType = ZP.ZP_TOPOLOGY_TRIANGLES;
        if (primType == PT_TRIANGLE_LIST) retType = ZP.ZP_TOPOLOGY_TRIANGLES;
        else if (primType == PT_TRIANGLE_STRIP) retType = ZP.ZP_TOPOLOGY_TRIANGLE_STRIP;
        else if (primType == PT_LINE_LIST) retType = ZP.ZP_TOPOLOGY_LINES;
        else if (primType == PT_LINE_STRIP) retType = ZP.ZP_TOPOLOGY_LINE_STRIP;
        else if (primType == PT_POINT_LIST) retType = ZP.ZP_TOPOLOGY_POINTS;
        else if (primType == PT_TRIANGLE_LIST_ADJ) retType = ZP.ZP_TOPOLOGY_TRIANGLES_ADJACENCY;
        else if (primType == PT_TRIANGLE_STRIP_ADJ) retType = ZP.ZP_TOPOLOGY_TRIANGLE_STRIP_ADJACENCY;
        else if (primType == PT_LINE_LIST_ADJ) retType = ZP.ZP_TOPOLOGY_LINES_ADJACENCY;
        else if (primType == PT_LINE_STRIP_ADJ) retType = ZP.ZP_TOPOLOGY_LINE_STRIP_ADJACENCY;
        return retType;
    }

    public int GetVB(int mesh, int vb)
    {
        return vertexBufferArray[meshArray[mesh].VertexBuffers[vb]].Buffer;
    }

    public int GetIB(int mesh)
    {
        return indexBufferArray[meshArray[mesh].IndexBuffer].Buffer;
    }

    public int GetVertexStride(int mesh, int vb)
    {
        return vertexBufferArray[meshArray[mesh].VertexBuffers[vb]].StrideBytes;
    }

    public int GetNumSubsets(int mesh)
    {
        return meshArray[mesh].Subsets.Length;
    }

    public SdkSubset GetSubset(int mesh, int subset)
    {
        return subsetArray[meshArray[mesh].Subsets[subset]];
    }

    public SdkMaterial GetMaterial(int material)
    {
        return materialArray[material];
    }

    public static bool IsErrorResource(int resource)
    {
        return resource == ERROR_RESOURCE_VALUE;
    }

    public int GetDiffuseRV(int material)
    {
        int resource = materialArray[material].DiffuseRV;
        return IsErrorResource(resource) ? whiteRV : resource;
    }
}
