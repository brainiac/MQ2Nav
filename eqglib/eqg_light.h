#pragma once

#include "eqg_resource.h"

namespace eqg {

class LightDefinition : public eqg::Resource
{
public:
	LightDefinition();
	~LightDefinition() override;

	static ResourceType GetStaticResourceType() { return ResourceType::LightDefinition; }

	std::string_view GetTag() const override { return m_tag; }

	uint32_t GetNumFrames() const { return (uint32_t)m_framesIntensity.size(); }

	float GetIntensity(uint32_t frame) const
	{
		if (frame < m_framesIntensity.size())
			return m_framesIntensity[frame];
		return 1.0f;
	}

	bool HasColors() const { return !m_framesColor.empty(); }

	const glm::vec3& GetColor(uint32_t frame) const
	{
		if (frame < (uint32_t)m_framesColor.size())
			return m_framesColor[frame];

		static glm::vec3 s_defaultColor(1.0f);
		return s_defaultColor;
	}

	int GetCurrentFrame() const { return m_currentFrame; }
	int GetUpdateInterval() const { return m_updateInterval; }

	bool Init(
		std::string_view tag,
		uint32_t frameCount,
		float* framesIntensity,
		glm::vec3* framesColor,
		int currentFrame,
		int updateInterval,
		bool skipFrames
	);

private:
	std::string m_tag;

	std::vector<float> m_framesIntensity;
	std::vector<glm::vec3> m_framesColor;
	int m_currentFrame = 0;
	int m_updateInterval = 0;
	bool m_skipFrames = false;
};
using LightDefinitionPtr = std::shared_ptr<LightDefinition>;

// Instance of a point light
class PointLight
{
public:
	PointLight(ResourceManager* resourceMgr, std::string_view name,
		const LightDefinitionPtr& lightDef, const glm::vec3& pos, float radius);
	virtual ~PointLight();

	const std::string& GetName() const { return m_name; }
	float GetRadius() const { return m_radius; }
	const glm::vec3& GetPosition() const { return m_position; }
	const LightDefinitionPtr& GetDefinition() const { return m_definition; }

	void SetDynamic(bool dynamic) { m_dynamic = dynamic; }
	bool IsDynamic() const { return m_dynamic; }

private:
	std::string              m_name;
	ResourceManager*         m_resourceMgr;
	LightDefinitionPtr       m_definition;
	glm::vec3                m_position;
	float                    m_radius;
	bool                     m_dynamic = false;
};

} // namespace eqg
