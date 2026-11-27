// Skyfield RC - minimal XML DOM with CRRCSim SimpleXMLTransfer access semantics:
//   FindChild("a.b")          -> nested child elements by tag name
//   GetDouble("a.b.attr", d)  -> attribute "attr" of child a/b (default d)
// Missing required values are recorded in XmlErrors() instead of throwing,
// because Unreal modules are built without C++ exceptions.
#pragma once

#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace crrc
{
class XNode
{
public:
	std::string Name;
	std::vector<std::pair<std::string, std::string>> Attrs;
	std::vector<std::unique_ptr<XNode>> Children;
	std::string Text;

	const XNode* FindChild(const std::string& Path) const;
	bool HasChild(const std::string& Path) const { return FindChild(Path) != nullptr; }
	bool HasAttr(const std::string& AttrName) const;
	const std::string* Attr(const std::string& AttrName) const;

	/** Without a default, a missing value is reported via XmlErrors(). */
	std::string GetString(const std::string& Path) const;
	std::string GetString(const std::string& Path, const std::string& Def) const;
	double GetDouble(const std::string& Path) const;
	double GetDouble(const std::string& Path, double Def) const;
	int GetInt(const std::string& Path) const { return static_cast<int>(GetDouble(Path)); }
	int GetInt(const std::string& Path, int Def) const { return static_cast<int>(GetDouble(Path, Def)); }

	/** Children with a given tag name. */
	std::vector<const XNode*> ChildrenNamed(const std::string& Tag) const;

private:
	const std::string* Resolve(const std::string& Path) const;
};

/** Parses an XML document; returns nullptr and fills Error on failure. */
std::unique_ptr<XNode> ParseXml(const std::string& Text, std::string* Error);

/** Errors collected while reading values (missing required attributes). */
std::vector<std::string>& XmlErrors();
} // namespace crrc
