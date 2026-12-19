// Ported from SDKmesh.cpp and SDKmesh.h (MIT, Microsoft): CDXUTSDKMesh as the tutorials and the shadow samples use it.
// Vertex and index buffers, meshes with their bounding boxes, subsets, frames (as the tree Render walks) and the diffuse
// texture of each material. Animation, normal and specular textures are not read.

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
    public int DataOffset = 0;
    public int Buffer = 0;
}

class SdkIndexBuffer
{
    public int NumIndices = 0;
    public int SizeBytes = 0;
    public int IndexType = 0;
    public int DataOffset = 0;
    public int Buffer = 0;
}

class SdkMeshEntry
{
    public int[] VertexBuffers = null;
    public int IndexBuffer = 0;
    public int[] Subsets = null;
    public float[] BoundingBoxCenter = new float[3];
    public float[] BoundingBoxExtents = new float[3];
}

class SdkFrame
{
    public int Mesh = 0;
    public int ParentFrame = 0;
    public int ChildFrame = 0;
    public int SiblingFrame = 0;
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
    public const int INVALID_FRAME = -1;
    public const int INVALID_MESH = -1;

    SdkVertexBuffer[] vertexBufferArray = null;
    SdkIndexBuffer[] indexBufferArray = null;
    SdkMeshEntry[] meshArray = null;
    SdkSubset[] subsetArray = null;
    SdkFrame[] frameArray = null;
    SdkMaterial[] materialArray = null;
    Dictionary<string, int> textureCache = new Dictionary<string, int>();
    byte[] fileData = null;
    int whiteRV = 0;
    int blackRV = 0;
    int lastDiffuse = 0;
    int boundPipeline = 0;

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
        return Create(path, true);
    }

    public bool Create(string path, bool forceSrgb)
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
        int numFrames = Read32(data, 48);
        int numMaterials = Read32(data, 52);
        int vertexStreamHeadersOffset = Read32(data, 56);
        int indexStreamHeadersOffset = Read32(data, 64);
        int meshDataOffset = Read32(data, 72);
        int subsetDataOffset = Read32(data, 80);
        int frameDataOffset = Read32(data, 88);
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
            vb.DataOffset = dataOffset;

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
            ib.DataOffset = dataOffset;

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

        frameArray = new SdkFrame[numFrames];
        for (int i = 0; i < numFrames; i++)
        {
            int at = frameDataOffset + i * 184;
            SdkFrame frame = new SdkFrame();
            frame.Mesh = Read32(data, at + 100);
            frame.ParentFrame = Read32(data, at + 104);
            frame.ChildFrame = Read32(data, at + 108);
            frame.SiblingFrame = Read32(data, at + 112);
            frameArray[i] = frame;
        }

        fileData = data;
        UpdateBoundingVolumes();

        materialArray = new SdkMaterial[numMaterials];
        for (int i = 0; i < numMaterials; i++)
        {
            int at = materialDataOffset + i * 1256;
            SdkMaterial material = new SdkMaterial();
            material.DiffuseTexture = ReadString(data, at + MAX_MATERIAL_NAME + MAX_MATERIAL_PATH, MAX_TEXTURE_NAME);
            if (material.DiffuseTexture.Length > 0)
            {
                string texturePath = meshPath + material.DiffuseTexture;
                if (textureCache.ContainsKey(texturePath))
                {
                    material.DiffuseRV = textureCache[texturePath];
                }
                else
                {
                    if (texturePath.EndsWith(".jpg") || texturePath.EndsWith(".JPG"))
                    {
                        material.DiffuseRV = Jpeg.LoadTexture(texturePath, forceSrgb);
                    }
                    else
                    {
                        material.DiffuseRV = Dds.Load(texturePath, forceSrgb);
                    }
                    textureCache[texturePath] = material.DiffuseRV;
                }
                if (material.DiffuseRV == 0)
                {
                    Console.WriteLine("SdkMesh: cannot load " + texturePath);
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
        if (blackRV != 0)
        {
            ZP.zp_texture_destroy(blackRV);
            blackRV = 0;
        }
        foreach (KeyValuePair<string, int> entry in textureCache)
        {
            if (entry.Value > 0)
            {
                ZP.zp_texture_destroy(entry.Value);
            }
        }
        textureCache.Clear();
        for (int i = 0; i < indexBufferArray.Length; i++)
        {
            ZP.zp_buffer_destroy(indexBufferArray[i].Buffer);
        }
        for (int i = 0; i < vertexBufferArray.Length; i++)
        {
            ZP.zp_buffer_destroy(vertexBufferArray[i].Buffer);
        }
    }

    static float ReadFloat(byte[] data, int at)
    {
        return BitConverter.Int32BitsToSingle(Read32(data, at));
    }

    void UpdateBoundingVolumes()
    {
        for (int meshi = 0; meshi < meshArray.Length; meshi++)
        {
            float[] lower = new float[] { float.MaxValue, float.MaxValue, float.MaxValue };
            float[] upper = new float[] { -float.MaxValue, -float.MaxValue, -float.MaxValue };
            SdkMeshEntry currentMesh = meshArray[meshi];
            SdkIndexBuffer indexBuffer = indexBufferArray[currentMesh.IndexBuffer];
            SdkVertexBuffer vertexBuffer = vertexBufferArray[currentMesh.VertexBuffers[0]];
            int indsize = indexBuffer.IndexType == IT_16BIT ? 2 : 4;
            int stride = vertexBuffer.StrideBytes;

            for (int subset = 0; subset < currentMesh.Subsets.Length; subset++)
            {
                SdkSubset pSubset = GetSubset(meshi, subset);
                for (int vertind = pSubset.IndexStart; vertind < pSubset.IndexStart + pSubset.IndexCount; vertind++)
                {
                    int currentInd = indsize == 2 ? Read16(fileData, indexBuffer.DataOffset + vertind * 2) : Read32(fileData, indexBuffer.DataOffset + vertind * 4);
                    int at = vertexBuffer.DataOffset + stride * currentInd;
                    float x = ReadFloat(fileData, at);
                    float y = ReadFloat(fileData, at + 4);
                    float z = ReadFloat(fileData, at + 8);
                    if (x < lower[0]) lower[0] = x;
                    if (y < lower[1]) lower[1] = y;
                    if (z < lower[2]) lower[2] = z;
                    if (x > upper[0]) upper[0] = x;
                    if (y > upper[1]) upper[1] = y;
                    if (z > upper[2]) upper[2] = z;
                }
            }

            float[] half = new float[] { (upper[0] - lower[0]) * 0.5f, (upper[1] - lower[1]) * 0.5f, (upper[2] - lower[2]) * 0.5f };
            currentMesh.BoundingBoxCenter = new float[] { lower[0] + half[0], lower[1] + half[1], lower[2] + half[2] };
            currentMesh.BoundingBoxExtents = half;
        }
    }

    public int GetNumMeshes()
    {
        return meshArray.Length;
    }

    public SdkMeshEntry GetMesh(int mesh)
    {
        return meshArray[mesh];
    }

    public List<int> GetVertexStrides()
    {
        List<int> strides = new List<int>();
        for (int i = 0; i < meshArray.Length; i++)
        {
            int stride = GetVertexStride(i, 0);
            if (!strides.Contains(stride))
            {
                strides.Add(stride);
            }
        }
        return strides;
    }

    // pipelines maps a vertex stride to the pipeline for it; the diffuse texture of each subset goes to diffuseSlot when bindDiffuse is set
    public void Render(Dictionary<int, int> pipelines, int diffuseSlot, int sampler, bool bindDiffuse)
    {
        boundPipeline = 0;
        RenderFrame(0, pipelines, diffuseSlot, sampler, bindDiffuse);
    }

    void RenderFrame(int frame, Dictionary<int, int> pipelines, int diffuseSlot, int sampler, bool bindDiffuse)
    {
        if (frameArray.Length == 0)
        {
            return;
        }
        if (frameArray[frame].Mesh != INVALID_MESH)
        {
            RenderMesh(frameArray[frame].Mesh, pipelines, diffuseSlot, sampler, bindDiffuse);
        }
        if (frameArray[frame].ChildFrame != INVALID_FRAME)
        {
            RenderFrame(frameArray[frame].ChildFrame, pipelines, diffuseSlot, sampler, bindDiffuse);
        }
        if (frameArray[frame].SiblingFrame != INVALID_FRAME)
        {
            RenderFrame(frameArray[frame].SiblingFrame, pipelines, diffuseSlot, sampler, bindDiffuse);
        }
    }

    void RenderMesh(int iMesh, Dictionary<int, int> pipelines, int diffuseSlot, int sampler, bool bindDiffuse)
    {
        SdkMeshEntry pMesh = meshArray[iMesh];
        int stride = GetVertexStride(iMesh, 0);
        int pipeline = pipelines[stride];
        if (pipeline != boundPipeline)
        {
            ZP.zp_bind_pipeline(pipeline);
            boundPipeline = pipeline;
        }
        ZP.zp_bind_vertex_buffer(0, GetVB(iMesh, 0), 0);
        ZP.zp_bind_index_buffer(GetIB(iMesh));

        for (int subset = 0; subset < pMesh.Subsets.Length; subset++)
        {
            SdkSubset pSubset = subsetArray[pMesh.Subsets[subset]];
            SdkMaterial pMat = materialArray[pSubset.MaterialID];
            if (diffuseSlot >= 0 && !IsErrorResource(pMat.DiffuseRV))
            {
                lastDiffuse = pMat.DiffuseRV;
            }
            if (bindDiffuse)
            {
                if (lastDiffuse == 0 && blackRV == 0)
                {
                    blackRV = ZP.zp_texture_create(ZP.ZP_TEXTURE_2D, ZP.ZP_FORMAT_RGBA8_SRGB, 1, 1, 1, 1, 1, ZP.ZP_TEXTURE_SAMPLED);
                    ZP.zp_texture_update(blackRV, 0, 0, new byte[] { 0, 0, 0, 0 }, 4);
                }
                ZP.zp_bind_texture(diffuseSlot, lastDiffuse == 0 ? blackRV : lastDiffuse, sampler);
            }
            ZP.zp_draw_indexed(pSubset.IndexCount, pSubset.IndexStart, 1, pSubset.VertexStart, 0);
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
